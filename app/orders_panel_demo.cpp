#include <QApplication>
#include <QDir>
#include <QProcess>
#include <QTemporaryDir>

#include "orders_panel.h"

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir fifoDirectory;
    if (!fifoDirectory.isValid()) {
        return 1;
    }

    QProcess gateway;
    OrdersPanel panel(&gateway);
    panel.setWindowTitle(OrdersPanel::tr("Orders"));
    panel.resize(480, 280);

    bool closing = false;
    QObject::connect(&app, &QApplication::lastWindowClosed, &app, [&] {
        closing = true;
        if (gateway.state() == QProcess::NotRunning) {
            app.quit();
        } else {
            gateway.closeWriteChannel();
        }
    });
    QObject::connect(&gateway, &QProcess::stateChanged, &app, [&](QProcess::ProcessState state) {
        if (closing && state == QProcess::NotRunning) {
            app.quit();
        }
    });
    panel.show();
    gateway.start(QDir(QApplication::applicationDirPath()).filePath("gateway"),
                  {"--directory", fifoDirectory.path(), "--interactive"});
    return app.exec();
}
