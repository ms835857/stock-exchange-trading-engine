#include "market_panel.h"

#include <QApplication>
#include <QDir>
#include <QProcess>
#include <QTimer>

#include <csignal>
#include <iostream>
#include <sys/types.h>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.size() > 2) {
        std::cerr << "Usage: market_panel_demo [fifo-directory]\n";
        return 1;
    }
    const auto fifoDirectory = arguments.size() == 2
        ? QDir::current().absoluteFilePath(arguments[1]) : QStringLiteral("/tmp/b17");
    if (!QDir().mkpath(fifoDirectory)) {
        std::cerr << "market_panel_demo: cannot create FIFO directory\n";
        return 1;
    }
    const QDir binaries(QApplication::applicationDirPath());
    app.setQuitOnLastWindowClosed(false);

    QProcess feed;
    feed.setWorkingDirectory(fifoDirectory);
    feed.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QProcess pageCache;
    pageCache.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    MarketPanel panel(&feed, &pageCache);
    panel.resize(940, 570);

    bool closing = false;
    const auto stopFeed = [&] {
        if (feed.state() == QProcess::Running) {
            kill(static_cast<pid_t>(feed.processId()), SIGINT);
        }
    };
    const auto quitWhenStopped = [&] {
        if (closing && feed.state() == QProcess::NotRunning &&
            pageCache.state() == QProcess::NotRunning) app.quit();
    };
    QObject::connect(&app, &QApplication::lastWindowClosed, &app, [&] {
        closing = true;
        stopFeed();
        if (pageCache.state() != QProcess::NotRunning) pageCache.kill();
        quitWhenStopped();
        QTimer::singleShot(2000, &app, [&] {
            if (feed.state() != QProcess::NotRunning) feed.kill();
        });
    });
    QObject::connect(&feed, &QProcess::started, &app, [&] { if (closing) stopFeed(); });
    for (auto *process : {&feed, &pageCache}) {
        QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                         &app, quitWhenStopped);
        QObject::connect(process, &QProcess::errorOccurred, &app, quitWhenStopped);
    }

    panel.show();
    pageCache.start(binaries.filePath("page_cache"), QStringList{});
    feed.start(binaries.filePath("feed"), {fifoDirectory});
    return app.exec();
}
