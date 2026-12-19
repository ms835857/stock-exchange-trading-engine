#include "book_panel.h"
#include "orders_panel.h"
#ifdef HAS_MARKET_PANEL
#include "market_panel.h"
#endif

#include <QApplication>
#include <QFileInfo>
#include <QLabel>
#include <QMainWindow>
#include <QProcess>
#include <QSocketNotifier>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

namespace {

volatile std::sig_atomic_t interruptWriter = -1;

void notifyInterrupt(int) {
    const int previousError = errno;
    const char byte = 1;
    const auto written = write(interruptWriter, &byte, sizeof(byte));
    (void)written;
    errno = previousError;
}

void interruptProcess(QProcess &process) {
    if (process.state() == QProcess::Running) {
        kill(static_cast<pid_t>(process.processId()), SIGINT);
    }
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc != 4) {
        std::fprintf(stderr, "Usage: %s GATEWAY ENGINE FEED\n", argv[0]);
        return 2;
    }
    const QFileInfo gatewayProgram(QString::fromLocal8Bit(argv[1]));
    const QFileInfo engineProgram(QString::fromLocal8Bit(argv[2]));
    const QFileInfo feedProgram(QString::fromLocal8Bit(argv[3]));
    for (const auto *program : {&gatewayProgram, &engineProgram, &feedProgram}) {
        if (!program->isFile() || !program->isExecutable()) {
            std::fprintf(stderr, "Executable unavailable: %s\n", qPrintable(program->filePath()));
            return 2;
        }
    }
#ifdef HAS_MARKET_PANEL
    const QFileInfo pageCacheProgram(feedProgram.absolutePath() + QStringLiteral("/page_cache"));
    if (!pageCacheProgram.isFile() || !pageCacheProgram.isExecutable()) {
        std::fprintf(stderr, "Executable unavailable: %s\n", qPrintable(pageCacheProgram.filePath()));
        return 2;
    }
#endif

    QTemporaryDir exchangeDirectory;
    if (!exchangeDirectory.isValid()) {
        std::fprintf(stderr, "Could not create a temporary exchange directory\n");
        return 1;
    }
    const QString directory = exchangeDirectory.path();

    int signalSockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, signalSockets) == -1) {
        std::perror("socketpair");
        return 1;
    }
    interruptWriter = signalSockets[1];
    struct sigaction action {}, previousAction {};
    action.sa_handler = notifyInterrupt;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, &previousAction) == -1) {
        std::perror("sigaction");
        close(signalSockets[0]);
        close(signalSockets[1]);
        return 1;
    }

    QProcess gateway, engine, feed;
#ifdef HAS_MARKET_PANEL
    QProcess pageCache;
#endif
    const std::array<QProcess *, 3> processes{&gateway, &engine, &feed};
    gateway.setWorkingDirectory(gatewayProgram.absolutePath());
    engine.setWorkingDirectory(directory);
    feed.setWorkingDirectory(directory);

    QMainWindow window;
    auto *tabs = new QTabWidget(&window);
    tabs->addTab(new OrdersPanel(&gateway, tabs), QObject::tr("Orders"));
    tabs->addTab(new BookPanel(&engine, tabs), QObject::tr("Order Book"));
#ifdef HAS_MARKET_PANEL
    tabs->addTab(new MarketPanel(&feed, &pageCache, tabs), QObject::tr("Market"));
#else
    tabs->addTab(new QLabel(QObject::tr("Market panel source is unavailable in this checkout."), tabs),
                 QObject::tr("Market"));
    QObject::connect(&feed, &QProcess::readyReadStandardOutput, &window, [&] {
        feed.readAllStandardOutput();
    });
#endif
    window.setCentralWidget(tabs);
    window.setWindowTitle(QObject::tr("Stock Exchange Trading Engine"));
    window.resize(920, 620);

    bool stopping = false;
    int exitCode = 0;
    const auto quitWhenStopped = [&] {
        if (stopping && gateway.state() == QProcess::NotRunning &&
            engine.state() == QProcess::NotRunning && feed.state() == QProcess::NotRunning) {
            app.exit(exitCode);
        }
    };
    const auto shutdown = [&] {
        if (stopping) {
            return;
        }
        stopping = true;
#ifdef HAS_MARKET_PANEL
        if (pageCache.state() != QProcess::NotRunning) {
            pageCache.kill();
            pageCache.waitForFinished(1000);
        }
#endif
        for (auto *process : processes) {
            interruptProcess(*process);
        }
        QTimer::singleShot(3000, &app, [&] {
            for (auto *process : processes) {
                if (process->state() != QProcess::NotRunning) {
                    process->kill();
                }
            }
        });
        quitWhenStopped();
    };
    const auto reportFailure = [&](QProcess &process) {
        exitCode = 1;
        std::fprintf(stderr, "%s stopped unexpectedly\n", qPrintable(process.program()));
        shutdown();
    };
    for (auto *process : processes) {
        process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
        QObject::connect(process, &QProcess::started, &app, [&, process] {
            if (stopping) {
                interruptProcess(*process);
            }
        });
        QObject::connect(process, &QProcess::errorOccurred, &app, [&, process](QProcess::ProcessError error) {
            if (!stopping && error == QProcess::FailedToStart) {
                reportFailure(*process);
            }
        });
        QObject::connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), &app,
                         [&, process](int, QProcess::ExitStatus) {
            if (!stopping) {
                reportFailure(*process);
            }
            quitWhenStopped();
        });
    }

    QSocketNotifier interruptNotifier(signalSockets[0], QSocketNotifier::Read);
    QObject::connect(&interruptNotifier, &QSocketNotifier::activated, &app, [&] {
        char bytes[32];
        const auto count = read(signalSockets[0], bytes, sizeof(bytes));
        if (count > 0) {
            shutdown();
        }
    });
    QObject::connect(&app, &QApplication::lastWindowClosed, &app, shutdown);

    window.show();
    QTimer::singleShot(0, &app, [&] {
        if (stopping) {
            return;
        }
        engine.start(engineProgram.absoluteFilePath(), {directory});
        feed.start(feedProgram.absoluteFilePath(), {directory});
        gateway.start(gatewayProgram.absoluteFilePath(),
                      {"--directory", directory, "--interactive", "--spawn-traders", "--forward"});
#ifdef HAS_MARKET_PANEL
        pageCache.start(pageCacheProgram.absoluteFilePath(), QStringList{});
#endif
    });
    const int result = app.exec();
    interruptNotifier.setEnabled(false);
    sigaction(SIGINT, &previousAction, nullptr);
    close(signalSockets[0]);
    close(signalSockets[1]);
    return result;
}
