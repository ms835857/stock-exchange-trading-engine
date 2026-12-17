#include "market_panel.h"

#include "common/protocol.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QMap>
#include <QPainter>
#include <QPolygonF>
#include <QProcess>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

class MarketPriceChart : public QWidget {
public:
    explicit MarketPriceChart(QWidget *parent) : QWidget(parent) {
        setMinimumSize(335, 225);
        setAccessibleName(tr("Recent trade prices"));
    }

    void selectStock(const QString &stock) {
        selected_ = stock;
        update();
    }

    void addPrice(const QString &stock, int price) {
        auto &points = history_[stock];
        constexpr int maxPoints = 120;
        if (points.size() == maxPoints) points.removeFirst();
        points.append(price);
        if (stock == selected_) update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF plot = QRectF(rect()).adjusted(58, 16, -18, -36);
        const auto series = history_.constFind(selected_);
        if (series == history_.constEnd() || series->isEmpty()) {
            painter.setPen(QColor("#9caec5"));
            painter.drawText(rect(), Qt::AlignCenter, tr("Waiting for %1 trades").arg(selected_));
            return;
        }

        const auto [low, high] = std::minmax_element(series->cbegin(), series->cend());
        const qreal padding = std::max(1.0, (*high - *low) * 0.10);
        const qreal bottom = *low - padding;
        const qreal span = *high + padding - bottom;
        for (int step = 0; step <= 4; ++step) {
            const qreal fraction = step / 4.0;
            const qreal y = plot.bottom() - plot.height() * fraction;
            painter.setPen(QColor("#2c4058"));
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter.setPen(QColor("#9caec5"));
            painter.drawText(QRectF(0, y - 9, plot.left() - 8, 18),
                             Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(bottom + span * fraction, 'f', 1));
        }

        QPolygonF points;
        const int last = series->size() - 1;
        for (int index = 0; index <= last; ++index) {
            const qreal fraction = last == 0 ? 0.5 : static_cast<qreal>(index) / last;
            points.append(QPointF(plot.left() + plot.width() * fraction,
                                  plot.bottom() - plot.height() * (series->at(index) - bottom) / span));
        }
        const QColor priceColor("#55dfce");
        painter.setPen(QPen(priceColor, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(points);
        painter.setPen(Qt::NoPen);
        painter.setBrush(priceColor);
        painter.drawEllipse(points.last(), 4, 4);
        painter.setPen(QColor("#9caec5"));
        painter.drawText(QRectF(plot.left(), plot.bottom() + 7, plot.width(), 23),
                         Qt::AlignCenter, tr("Trade sequence"));
    }

private:
    QString selected_;
    QMap<QString, QVector<int>> history_;
};

namespace {

QFrame *card(QWidget *parent) {
    auto *frame = new QFrame(parent);
    frame->setObjectName("marketCard");
    return frame;
}

QLabel *heading(const QString &text, QWidget *parent) {
    auto *label = new QLabel(text, parent);
    label->setProperty("role", "heading");
    return label;
}

void configureTable(QTableWidget *table, const QStringList &columns) {
    table->setColumnCount(columns.size());
    table->setHorizontalHeaderLabels(columns);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(31);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setFocusPolicy(Qt::NoFocus);
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
}

void setCell(QTableWidget *table, int row, int column, const QString &text) {
    if (auto *item = table->item(row, column)) {
        item->setText(text);
    } else {
        auto *newItem = new QTableWidgetItem(text);
        newItem->setTextAlignment(column == 0 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter);
        table->setItem(row, column, newItem);
    }
}

} // namespace

MarketPanel::MarketPanel(QProcess *feed, QProcess *pageCache, QWidget *parent)
    : QWidget(parent), feed_(feed), status_(new QLabel(this)), haltButton_(new QPushButton(tr("Halt"), this)),
      threshold_(new QDoubleSpinBox(this)), applyThreshold_(new QPushButton(tr("Apply"), this)),
      ticker_(new QTableWidget(this)), faults_(new QTableWidget(this)),
      stockPicker_(new QComboBox(this)), chart_(new MarketPriceChart(this)) {
    setObjectName("marketPanel");
    setWindowTitle(tr("Market Data Feed"));
    setStyleSheet(R"(
        QWidget#marketPanel { background: #0d1726; color: #e7eef8; font-size: 13px; }
        QWidget#marketPanel QLabel { color: #e7eef8; }
        QLabel[role="title"] { font-size: 27px; font-weight: 700; }
        QLabel[role="heading"] { font-size: 15px; font-weight: 700; }
        QFrame#marketCard { background: #162438; border: 1px solid #2b3d54; border-radius: 10px; }
        QLabel#marketStatus { padding: 7px 11px; border-radius: 6px; font-weight: 700; }
        QLabel#marketStatus[tone="neutral"] { background: #26374c; color: #d4e2f3; }
        QLabel#marketStatus[tone="live"] { background: #174439; color: #a0f5dd; }
        QLabel#marketStatus[tone="halted"] { background: #582d2d; color: #ffd5c4; }
        QTableWidget { background: #162438; alternate-background-color: #1c2d43;
                       border: 0; color: #e7eef8; }
        QHeaderView::section { background: #23364d; color: #c4d3e7; border: 0; padding: 5px; }
        QTableWidget::item { padding: 4px 6px; }
        QPushButton, QComboBox, QDoubleSpinBox { background: #253a52; color: #edf4ff;
                       border: 1px solid #496583; border-radius: 5px; padding: 5px 8px; }
        QPushButton:enabled:hover, QComboBox:enabled:hover { background: #34536f; }
        QPushButton:disabled, QDoubleSpinBox:disabled { color: #8698ae; border-color: #30445b; }
        QPushButton#haltButton:enabled { background: #543332; border-color: #9f665c; }
        QComboBox QAbstractItemView { background: #253a52; color: #edf4ff; }
    )");

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 21, 22, 22);
    layout->setSpacing(14);
    auto *top = new QHBoxLayout;
    auto *title = new QLabel(tr("Market Data Feed"), this);
    title->setProperty("role", "title");
    top->addWidget(title);
    top->addStretch();
    status_->setObjectName("marketStatus");
    top->addWidget(status_);
    layout->addLayout(top);

    auto *controlCard = card(this);
    auto *controls = new QHBoxLayout(controlCard);
    controls->setContentsMargins(13, 9, 13, 9);
    haltButton_->setObjectName("haltButton");
    controls->addWidget(haltButton_);
    controls->addStretch();
    auto *thresholdLabel = new QLabel(tr("Circuit breaker threshold"), controlCard);
    thresholdLabel->setBuddy(threshold_);
    controls->addWidget(thresholdLabel);
    threshold_->setObjectName("thresholdInput");
    threshold_->setRange(0.01, 10000.00);
    threshold_->setValue(10.00);
    threshold_->setSuffix(" %");
    threshold_->setToolTip(tr("Send this threshold to Feed to enable the automatic circuit breaker"));
    controls->addWidget(threshold_);
    applyThreshold_->setObjectName("applyThreshold");
    controls->addWidget(applyThreshold_);
    layout->addWidget(controlCard);

    auto *body = new QHBoxLayout;
    body->setSpacing(14);
    auto *chartCard = card(this);
    auto *chartLayout = new QVBoxLayout(chartCard);
    auto *chartHeader = new QHBoxLayout;
    chartHeader->addWidget(heading(tr("Trade price"), chartCard));
    chartHeader->addStretch();
    stockPicker_->setAccessibleName(tr("Chart stock"));
    chartHeader->addWidget(stockPicker_);
    chartLayout->addLayout(chartHeader);
    chartLayout->addWidget(chart_, 1);
    body->addWidget(chartCard, 3);

    auto *dataCard = card(this);
    auto *dataLayout = new QVBoxLayout(dataCard);
    dataLayout->addWidget(heading(tr("Live ticker"), dataCard));
    ticker_->setObjectName("marketTicker");
    configureTable(ticker_, {tr("Stock"), tr("Last"), tr("High"), tr("Low"), tr("Volume")});
    for (const char *stock : exchange::stocks) {
        const int row = ticker_->rowCount();
        ticker_->insertRow(row);
        setCell(ticker_, row, 0, QString::fromLatin1(stock));
        for (int column = 1; column < ticker_->columnCount(); ++column) {
            setCell(ticker_, row, column, QStringLiteral("\u2013"));
        }
        stockPicker_->addItem(QString::fromLatin1(stock));
    }
    ticker_->setMinimumHeight(126);
    dataLayout->addWidget(ticker_, 1);
    dataLayout->addWidget(heading(tr("Page faults\u00a0\u00b7\u00a0fixed trace"), dataCard));
    faults_->setObjectName("marketFaults");
    configureTable(faults_, {tr("Frames"), QStringLiteral("FIFO"), QStringLiteral("LRU")});
    faults_->setMinimumHeight(194);
    dataLayout->addWidget(faults_, 1);
    body->addWidget(dataCard, 2);
    layout->addLayout(body, 1);

    connect(stockPicker_, &QComboBox::currentTextChanged, chart_, &MarketPriceChart::selectStock);
    chart_->selectStock(stockPicker_->currentText());
    connect(haltButton_, &QPushButton::clicked, this, [this] {
        sendCommand(halted_ ? QByteArray("RESUME\n") : QByteArray("HALT\n"));
    });
    connect(applyThreshold_, &QPushButton::clicked, this, [this] {
        sendCommand("THRESH " + QByteArray::number(threshold_->value(), 'f', 2) + '\n');
    });

    updateStatus(tr("Feed stopped"), "neutral", false);
    connect(feed, &QProcess::started, this, [this] {
        feedOutput_.clear();
        offline_ = false;
        halted_ = false;
        haltButton_->setText(tr("Halt"));
        updateStatus(tr("Waiting for trades"), "neutral", true);
    });
    connect(feed, &QProcess::readyReadStandardOutput, this, [this, feed] {
        readOutput(*feed, feedOutput_);
    });
    connect(feed, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, feed](int code, QProcess::ExitStatus exitStatus) {
        readOutput(*feed, feedOutput_);
        if (code != 0 || exitStatus != QProcess::NormalExit) {
            updateStatus(tr("Feed error"), "halted", false);
        } else if (!offline_) {
            updateStatus(tr("Feed stopped"), "neutral", false);
        }
    });
    connect(feed, &QProcess::errorOccurred, this, [this, feed](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            updateStatus(tr("Feed failed to start"), "halted", false);
            status_->setToolTip(feed->errorString());
        } else if (error == QProcess::WriteError) {
            updateStatus(tr("Feed command failed"), "halted", false);
        }
    });
    if (pageCache) {
        connect(pageCache, &QProcess::readyReadStandardOutput, this, [this, pageCache] {
            readOutput(*pageCache, cacheOutput_);
        });
        connect(pageCache, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
                [this, pageCache] { readOutput(*pageCache, cacheOutput_); });
    }
}

void MarketPanel::readOutput(QProcess &process, QByteArray &pending) {
    pending.append(process.readAllStandardOutput());
    int start = 0;
    int end;
    while ((end = pending.indexOf('\n', start)) >= 0) {
        handleLine(QString::fromUtf8(pending.constData() + start, end - start).trimmed());
        start = end + 1;
    }
    pending.remove(0, start);
}

void MarketPanel::handleLine(const QString &line) {
    const auto fields = line.split(' ', Qt::SkipEmptyParts);
    if (fields.isEmpty()) return;
    const QString &kind = fields.first();
    if (kind == "TICK" && fields.size() == 6) {
        updateTick(fields);
    } else if (kind == "HALTED" && fields.size() == 2 && (fields[1] == "0" || fields[1] == "1")) {
        halted_ = fields[1] == "1";
        haltButton_->setText(halted_ ? tr("Resume") : tr("Halt"));
        updateStatus(halted_ ? tr("Market halted") : tr("Market open"), halted_ ? "halted" : "live", true);
    } else if (kind == "OFFLINE" && fields.size() == 1) {
        offline_ = true;
        updateStatus(tr("Engine offline"), "neutral", false);
    } else if (kind == "FAULTS" && fields.size() == 4) {
        updateFaults(fields);
    }
}

void MarketPanel::updateTick(const QStringList &fields) {
    const int row = stockPicker_->findText(fields[1]);
    if (row == -1) return;
    bool lastValid, highValid, lowValid, volumeValid;
    const int last = fields[2].toInt(&lastValid);
    const int high = fields[3].toInt(&highValid);
    const int low = fields[4].toInt(&lowValid);
    const qulonglong volume = fields[5].toULongLong(&volumeValid);
    if (!lastValid || !highValid || !lowValid || !volumeValid || low <= 0 || last < low || last > high) return;

    setCell(ticker_, row, 1, QString::number(last));
    setCell(ticker_, row, 2, QString::number(high));
    setCell(ticker_, row, 3, QString::number(low));
    setCell(ticker_, row, 4, QString::number(volume));
    chart_->addPrice(fields[1], last);
    if (!halted_ && !offline_) updateStatus(tr("Market open"), "live", true);
}

void MarketPanel::updateFaults(const QStringList &fields) {
    const QString &policy = fields[1];
    if (policy != "FIFO" && policy != "LRU") return;
    bool framesValid, countValid;
    const int frames = fields[2].toInt(&framesValid);
    const qulonglong count = fields[3].toULongLong(&countValid);
    if (!framesValid || !countValid || frames <= 0) return;

    int row = 0;
    while (row < faults_->rowCount() && faults_->item(row, 0)->text().toInt() < frames) ++row;
    if (row == faults_->rowCount() || faults_->item(row, 0)->text().toInt() != frames) {
        faults_->insertRow(row);
        setCell(faults_, row, 0, QString::number(frames));
    }
    setCell(faults_, row, policy == "FIFO" ? 1 : 2, QString::number(count));
}

void MarketPanel::updateStatus(const QString &text, const QString &tone, bool controlsEnabled) {
    if (status_->property("tone") != tone) {
        status_->setProperty("tone", tone);
        status_->style()->unpolish(status_);
        status_->style()->polish(status_);
    }
    status_->setText(text);
    haltButton_->setEnabled(controlsEnabled);
    threshold_->setEnabled(controlsEnabled);
    applyThreshold_->setEnabled(controlsEnabled);
}

void MarketPanel::sendCommand(const QByteArray &command) {
    if (feed_ && feed_->state() == QProcess::Running && !offline_ &&
        feed_->write(command) != command.size()) {
        updateStatus(tr("Feed command failed"), "halted", false);
    }
}
