#include <QApplication>
#include <QProcess>
#include <QTableWidget>
#include <QTimer>
#include <cstring>

#include "book_panel.h"

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QProcess engine;
    BookPanel panel(&engine);
    panel.resize(900, 720);
    panel.show();
    const char *script =
        "printf 'BOOK ABC BIDS 105:'; sleep 0.05; "
        "printf '7 ASKS 100:2,101:8\\n'"
        "'TRADE 1 ABC 100 4 T0 T2 1234567890000\\n'"
        "'BAL T0 999300 ABC:1007,XYZ:1000,PQR:1000\\n'"
        "'SETTLE 1 0\\n'";
    engine.start("/bin/sh", {"-c", script});
    if (argc == 2 && std::strcmp(argv[1], "--smoke") == 0) {
        QTimer::singleShot(250, &app, [&] {
            const auto tables = panel.findChildren<QTableWidget *>();
            const bool ready = tables.size() == 3 &&
                tables.at(0)->item(0, 1) && tables.at(0)->item(0, 1)->text() == "105:7" &&
                tables.at(1)->rowCount() == 1 &&
                tables.at(2)->item(0, 2) && tables.at(2)->item(0, 2)->text() == "1007";
            app.exit(ready ? 0 : 1);
        });
    }
    return app.exec();
}
