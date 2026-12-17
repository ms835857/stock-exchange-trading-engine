#include "book_panel.h"

#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QTableWidget *table(const QStringList &headings, QWidget *parent) {
    auto *widget = new QTableWidget(0, headings.size(), parent);
    widget->setHorizontalHeaderLabels(headings);
    widget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    widget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    widget->setSelectionBehavior(QAbstractItemView::SelectRows);
    return widget;
}

void put(QTableWidget *widget, int row, int column, const QString &value) {
    widget->setItem(row, column, new QTableWidgetItem(value));
}

int stockRow(const QString &stock) {
    if (stock == "ABC") return 0;
    if (stock == "XYZ") return 1;
    if (stock == "PQR") return 2;
    return -1;
}

int traderRow(const QString &trader) {
    if (trader.size() != 2 || trader.at(0) != QChar('T') ||
        trader.at(1) < QChar('0') || trader.at(1) > QChar('3')) return -1;
    return trader.at(1).digitValue();
}

} // namespace

BookPanel::BookPanel(QProcess *engine, QWidget *parent)
    : QWidget(parent), engine_(engine) {
    auto *layout = new QVBoxLayout(this);
    status_ = new QLabel("Engine ready", this);
    settlement_ = new QLabel("Settled 0  |  Unsettled 0", this);
    books_ = table({"Stock", "Bids", "Asks"}, this);
    trades_ = table({"Trade", "Stock", "Price", "Qty", "Buyer", "Seller", "Time (ms)"}, this);
    balances_ = table({"Trader", "Available cash", "ABC", "XYZ", "PQR"}, this);

    books_->setRowCount(3);
    balances_->setRowCount(4);
    const QStringList stocks{"ABC", "XYZ", "PQR"};
    for (int row = 0; row < stocks.size(); ++row) {
        put(books_, row, 0, stocks.at(row));
        put(books_, row, 1, "-");
        put(books_, row, 2, "-");
    }
    for (int row = 0; row < 4; ++row) {
        put(balances_, row, 0, QString("T%1").arg(row));
    }

    layout->addWidget(status_);
    layout->addWidget(new QLabel("Order book", this));
    layout->addWidget(books_);
    layout->addWidget(new QLabel("Recent trades", this));
    layout->addWidget(trades_);
    layout->addWidget(new QLabel("Available balances", this));
    layout->addWidget(balances_);
    layout->addWidget(settlement_);

    connect(engine_, &QProcess::readyReadStandardOutput, this, [this] { readEngineOutput(); });
}

void BookPanel::readEngineOutput() {
    pendingOutput_ += engine_->readAllStandardOutput();
    while (true) {
        const int newline = pendingOutput_.indexOf('\n');
        if (newline < 0) break;
        const QByteArray line = pendingOutput_.left(newline);
        pendingOutput_.remove(0, newline + 1);
        handleLine(QString::fromUtf8(line).trimmed());
    }
}

void BookPanel::handleLine(const QString &line) {
    const QStringList fields = line.split(' ', Qt::SkipEmptyParts);
    if (fields.isEmpty()) return;
    const QString &kind = fields.at(0);
    if (kind == "BOOK") updateBook(fields);
    else if (kind == "TRADE") updateTrade(fields);
    else if (kind == "BAL") updateBalance(fields);
    else if (kind == "SETTLE" && fields.size() == 3) {
        settlement_->setText(QString("Settled %1  |  Unsettled %2")
                                 .arg(fields.at(1), fields.at(2)));
    } else if (kind == "HALTED" && fields.size() == 2) {
        status_->setText(fields.at(1) == "1" ? "Matching halted" : "Matching running");
    } else if (kind == "REJ" && fields.size() >= 3) {
        status_->setText(QString("Rejected %1: %2").arg(fields.at(1), fields.mid(2).join(' ')));
    }
}

void BookPanel::updateBook(const QStringList &fields) {
    if (fields.size() != 6 || fields.at(2) != "BIDS" || fields.at(4) != "ASKS") return;
    const int row = stockRow(fields.at(1));
    if (row < 0) return;
    put(books_, row, 1, fields.at(3));
    put(books_, row, 2, fields.at(5));
}

void BookPanel::updateTrade(const QStringList &fields) {
    if (fields.size() != 8 || stockRow(fields.at(2)) < 0) return;
    trades_->insertRow(0);
    for (int column = 0; column < 7; ++column) {
        put(trades_, 0, column, fields.at(column + 1));
    }
    if (trades_->rowCount() > 50) trades_->removeRow(50);
}

void BookPanel::updateBalance(const QStringList &fields) {
    if (fields.size() != 4) return;
    const int row = traderRow(fields.at(1));
    const QStringList holdings = fields.at(3).split(',');
    if (row < 0 || holdings.size() != 3) return;
    put(balances_, row, 1, fields.at(2));
    for (int stock = 0; stock < 3; ++stock) {
        const QStringList pair = holdings.at(stock).split(':');
        if (pair.size() != 2 || stockRow(pair.at(0)) != stock) return;
        put(balances_, row, stock + 2, pair.at(1));
    }
}
