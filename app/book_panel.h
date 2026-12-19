#pragma once

#include <QWidget>

class QLabel;
class QProcess;
class QTableWidget;

class BookPanel : public QWidget {
public:
    explicit BookPanel(QProcess *engine, QWidget *parent = nullptr);
    void handleLine(const QString &line);

private:
    void readEngineOutput();
    void updateBook(const QStringList &fields);
    void updateTrade(const QStringList &fields);
    void updateBalance(const QStringList &fields);

    QProcess *engine_;
    QByteArray pendingOutput_;
    QTableWidget *books_;
    QTableWidget *trades_;
    QTableWidget *balances_;
    QLabel *settlement_;
    QLabel *status_;
};
