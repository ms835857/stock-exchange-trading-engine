#include "orders_panel.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStringList>
#include <QUuid>

#include "../common/protocol.hpp"

OrdersPanel::OrdersPanel(QProcess *gateway, QWidget *parent)
    : QWidget(parent), gateway_(gateway), stock_(new QComboBox(this)),
      side_(new QComboBox(this)), price_(new QSpinBox(this)),
      quantity_(new QSpinBox(this)), submit_(new QPushButton(tr("Submit order"), this)),
      connection_(new QLabel(this)), stats_(new QLabel(tr("Waiting for statistics"), this)),
      result_(new QLabel(this)), halt_(new QLabel(tr("Awaiting status"), this)) {
    for (const char *stock : exchange::stocks) {
        stock_->addItem(QString::fromLatin1(stock));
    }
    side_->addItem(tr("Buy"), QStringLiteral("B"));
    side_->addItem(tr("Sell"), QStringLiteral("S"));
    price_->setRange(1, 2147483647);
    price_->setValue(100);
    quantity_->setRange(1, 2147483647);
    stats_->setTextFormat(Qt::PlainText);
    result_->setTextFormat(Qt::PlainText);
    result_->setWordWrap(true);

    auto *form = new QFormLayout(this);
    form->addRow(tr("Stock"), stock_);
    form->addRow(tr("Side"), side_);
    form->addRow(tr("Price"), price_);
    form->addRow(tr("Quantity"), quantity_);
    form->addRow(submit_);
    form->addRow(tr("Gateway"), connection_);
    form->addRow(tr("Trading"), halt_);
    form->addRow(stats_);
    form->addRow(result_);

    const auto updateConnection = [this](QProcess::ProcessState state) {
        submit_->setEnabled(state == QProcess::Running);
        connection_->setText(state == QProcess::Running ? tr("Running") :
                            state == QProcess::Starting ? tr("Starting") : tr("Offline"));
        if (state == QProcess::NotRunning) {
            readGatewayOutput();
            pendingOutput_.clear();
            halt_->setText(tr("Awaiting status"));
        }
    };
    updateConnection(gateway_->state());
    connect(gateway_, &QProcess::stateChanged, this, updateConnection);
    connect(gateway_, &QProcess::readyReadStandardOutput, this, &OrdersPanel::readGatewayOutput);
    connect(gateway_, &QProcess::errorOccurred, this, [this] {
        result_->setText(gateway_->errorString());
    });
    connect(submit_, &QPushButton::clicked, this, &OrdersPanel::submitOrder);
}

void OrdersPanel::submitOrder() {
    const QString id = QStringLiteral("T0-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QByteArray order = QStringLiteral("ORDER %1 T0 %2 %3 %4 %5\n")
        .arg(id, stock_->currentText(), side_->currentData().toString())
        .arg(price_->value()).arg(quantity_->value()).toUtf8();
    if (gateway_->write(order) != order.size()) {
        result_->setText(tr("Could not send order"));
        return;
    }
    result_->setText(tr("Sent %1").arg(id));
}

void OrdersPanel::readGatewayOutput() {
    if (!gateway_->isOpen()) {
        return;
    }
    pendingOutput_ += gateway_->readAllStandardOutput();
    int newline;
    while ((newline = pendingOutput_.indexOf('\n')) >= 0) {
        handleLine(QString::fromUtf8(pendingOutput_.constData(), newline).trimmed());
        pendingOutput_.remove(0, newline + 1);
    }
}

void OrdersPanel::handleLine(const QString &line) {
    const QStringList fields = line.split(' ', Qt::SkipEmptyParts);
    if (fields.size() == 5 && fields[0] == "STAT") {
        stats_->setText(tr("%1 orders/s · %2 queued · %3 accepted · %4 rejected")
                       .arg(fields[1], fields[2], fields[3], fields[4]));
    } else if (fields.size() == 2 && fields[0] == "ACC") {
        result_->setText(tr("Accepted %1").arg(fields[1]));
    } else if (fields.size() >= 3 && fields[0] == "REJ") {
        result_->setText(tr("Rejected %1 · %2").arg(fields[1], fields.mid(2).join(' ')));
    } else if (fields.size() == 2 && fields[0] == "HALTED" &&
               (fields[1] == "0" || fields[1] == "1")) {
        halt_->setText(fields[1] == "1" ? tr("Halted") : tr("Active"));
    }
}
