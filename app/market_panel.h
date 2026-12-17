#pragma once

#include <QByteArray>
#include <QPointer>
#include <QWidget>

class QLabel;
class QProcess;
class QPushButton;
class QTableWidget;
class QComboBox;
class QDoubleSpinBox;
class MarketPriceChart;

class MarketPanel : public QWidget {
public:
    explicit MarketPanel(QProcess *feed, QProcess *pageCache = nullptr,
                         QWidget *parent = nullptr);

private:
    void readOutput(QProcess &process, QByteArray &pending);
    void handleLine(const QString &line);
    void updateTick(const QStringList &fields);
    void updateFaults(const QStringList &fields);
    void updateStatus(const QString &text, const QString &tone, bool controlsEnabled);
    void sendCommand(const QByteArray &command);

    QPointer<QProcess> feed_;
    QByteArray feedOutput_;
    QByteArray cacheOutput_;
    QLabel *status_;
    QPushButton *haltButton_;
    QDoubleSpinBox *threshold_;
    QPushButton *applyThreshold_;
    QTableWidget *ticker_;
    QTableWidget *faults_;
    QComboBox *stockPicker_;
    MarketPriceChart *chart_;
    bool halted_ = false;
    bool offline_ = false;
};
