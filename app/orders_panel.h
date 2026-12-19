#pragma once

#include <QByteArray>
#include <QWidget>

class QComboBox;
class QLabel;
class QProcess;
class QPushButton;
class QSpinBox;

class OrdersPanel : public QWidget {
public:
    explicit OrdersPanel(QProcess *gateway, QWidget *parent = nullptr);
    void handleLine(const QString &line);

private:
    void readGatewayOutput();
    void submitOrder();

    QProcess *gateway_;
    QByteArray pendingOutput_;
    QComboBox *stock_;
    QComboBox *side_;
    QSpinBox *price_;
    QSpinBox *quantity_;
    QPushButton *submit_;
    QLabel *connection_;
    QLabel *stats_;
    QLabel *result_;
    QLabel *halt_;
};
