// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/ResourceMonitor.h"

#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif

#include "app/ResourceUsage.h"

namespace plumacode {

namespace {

// The second series in a colour of its own beside the first (the selection's), in any theme.
QColor secondColour(const QColor& first) {
    QColor c = first.toHsv();
    const int hue = c.hsvHue() < 0 ? 30 : (c.hsvHue() + 150) % 360;
    return QColor::fromHsv(hue, std::max(140, c.hsvSaturation()), c.value());
}

// A round top for the scale: 1, 2 or 5 times a power of ten.
double niceTop(double value) {
    if (value <= 0) return 1;
    const double power = std::pow(10.0, std::floor(std::log10(value)));
    for (const double step : {1.0, 2.0, 5.0, 10.0})
        if (value <= step * power) return step * power;
    return 10 * power;
}

QString percent(double value) { return QStringLiteral("%1%").arg(value, 0, 'f', value < 10 ? 1 : 0); }

qint64 openFilesLimit() {
#if defined(Q_OS_UNIX)
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) == 0 && limit.rlim_cur != RLIM_INFINITY) return qint64(limit.rlim_cur);
#endif
    return -1;
}

}  // namespace

UsageChart::UsageChart(const QString& title, QList<Series> series, std::function<QString(double)> format, QWidget* parent)
    : QWidget(parent), title_(title), series_(std::move(series)), format_(std::move(format)) {
    setMinimumHeight(100);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void UsageChart::paintEvent(QPaintEvent*) {
    const auto& history = ResourceSampler::instance()->history();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette& pal = palette();
    const QColor text = pal.color(QPalette::WindowText);
    QColor grid = text;
    grid.setAlphaF(0.15);
    const QColor colours[2] = {pal.color(QPalette::Highlight), secondColour(pal.color(QPalette::Highlight))};

    const QFontMetrics fm(font());
    const int top = fm.height() + 6;
    QRect plot = rect().adjusted(1, top, -1, -1);
    p.fillRect(plot, pal.color(QPalette::Base));
    p.setPen(grid);
    p.drawRect(plot.adjusted(0, 0, -1, -1));

    // The scale: from 0 to a round value over the highest point.
    const int n = int(history.size());
    double highest = minimumTop_;
    for (const Series& s : series_)
        for (int i = 0; i < n; ++i) highest = std::max(highest, s.value(i));
    const double scale = niceTop(highest / unit_) * unit_;
    for (int k = 1; k < 4; ++k) {
        const int y = plot.bottom() - plot.height() * k / 4;
        p.drawLine(plot.left(), y, plot.right(), y);
    }

    // Title and the current values, in the series' colours.
    int x = 0;
    p.setPen(text);
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    p.drawText(x, fm.ascent() + 2, title_);
    x += QFontMetrics(bold).horizontalAdvance(title_) + 12;
    p.setFont(font());
    for (int k = 0; k < series_.size(); ++k) {
        const QString label = series_[k].name + u' ' + (n > 0 ? format_(series_[k].value(n - 1)) : QStringLiteral("–"));
        p.fillRect(QRect(x, fm.ascent() + 2 - fm.ascent() / 2 - 4, 8, 8), colours[k % 2]);
        p.drawText(x + 12, fm.ascent() + 2, label);
        x += 12 + fm.horizontalAdvance(label) + 14;
    }
    const QString scaleText = format_(scale);
    QColor faint = text;
    faint.setAlphaF(0.55);
    p.setPen(faint);
    p.drawText(QRect(0, 0, width() - 2, top), Qt::AlignRight | Qt::AlignVCenter, scaleText);

    if (n < 2) return;
    // Five minutes across, the newest at the right.
    const double step = double(plot.width() - 2) / (ResourceSampler::kHistory - 1);
    for (int k = int(series_.size()) - 1; k >= 0; --k) {
        QPainterPath line;
        for (int i = 0; i < n; ++i) {
            const double px = plot.right() - 1 - (n - 1 - i) * step;
            const double py = plot.bottom() - 1 - std::clamp(series_[k].value(i) / scale, 0.0, 1.0) * (plot.height() - 2);
            if (i == 0) line.moveTo(px, py);
            else line.lineTo(px, py);
        }
        QPainterPath area = line;
        area.lineTo(plot.right() - 1, plot.bottom() - 1);
        area.lineTo(plot.right() - 1 - (n - 1) * step, plot.bottom() - 1);
        area.closeSubpath();
        QColor fill = colours[k % 2];
        fill.setAlphaF(0.18);
        p.fillPath(area, fill);
        p.setPen(QPen(colours[k % 2], 1.5));
        p.drawPath(line);
    }
}

// ---------------------------------------------------------------------------------------------

ResourceMonitor* ResourceMonitor::instance() {
    static QPointer<ResourceMonitor> monitor;
    if (!monitor) monitor = new ResourceMonitor;
    return monitor;
}

void ResourceMonitor::showMonitor() {
    ResourceMonitor* m = instance();
    m->show();
    m->raise();
    m->activateWindow();
}

QString ResourceMonitor::formatBytes(double bytes) {
    if (bytes < 1024) return tr("%1 B").arg(qint64(bytes));
    if (bytes < 1024 * 1024) return tr("%1 KB").arg(bytes / 1024, 0, 'f', bytes < 10 * 1024 ? 1 : 0);
    if (bytes < 1024.0 * 1024 * 1024) return tr("%1 MB").arg(bytes / 1024 / 1024, 0, 'f', bytes < 10.0 * 1024 * 1024 ? 1 : 0);
    return tr("%1 GB").arg(bytes / 1024 / 1024 / 1024, 0, 'f', 2);
}

ResourceMonitor::ResourceMonitor(QWidget* parent) : QWidget(parent, Qt::Window) {
    setObjectName(QStringLiteral("resourceMonitor"));
    setWindowTitle(tr("Resource Monitor"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(640, 720);

    auto* layout = new QVBoxLayout(this);
    auto* numbers = new QGridLayout;
    numbers->setHorizontalSpacing(16);
    auto addRow = [this, numbers](int row, const QString& name) {
        auto* label = new QLabel(name, this);
        QFont f = label->font();
        f.setBold(true);
        label->setFont(f);
        auto* value = new QLabel(this);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        numbers->addWidget(label, row, 0, Qt::AlignTop);
        numbers->addWidget(value, row, 1);
        return value;
    };
    cpu_ = addRow(0, tr("CPU"));
    memory_ = addRow(1, tr("Memory"));
    disk_ = addRow(2, tr("Disk"));
    other_ = addRow(3, tr("Other"));
    numbers->setColumnStretch(1, 1);
    layout->addLayout(numbers);

    auto* sampler = ResourceSampler::instance();
    auto point = [sampler](int i) -> const ResourceSampler::Point& { return sampler->history()[size_t(i)]; };
    auto* cpuChart = new UsageChart(tr("CPU"),
                                    {{tr("PlumaCode"), [point](int i) { return point(i).cpu; }},
                                     {tr("Its processes"), [point](int i) { return point(i).childrenCpu; }}},
                                    percent, this);
    cpuChart->setMinimumTop(100);
    auto* memoryChart = new UsageChart(tr("Memory"),
                                       {{tr("PlumaCode"), [point](int i) { return double(point(i).memory); }},
                                        {tr("Its processes"), [point](int i) { return double(point(i).childrenMemory); }}},
                                       [](double v) { return formatBytes(v); }, this);
    memoryChart->setMinimumTop(64.0 * 1024 * 1024);
    memoryChart->setScaleUnit(1024.0 * 1024);
    auto* diskChart = new UsageChart(tr("Disk"),
                                     {{tr("Read"), [point](int i) { return point(i).readPerSecond; }},
                                      {tr("Written"), [point](int i) { return point(i).writePerSecond; }}},
                                     [](double v) { return tr("%1/s").arg(formatBytes(v)); }, this);
    diskChart->setMinimumTop(1024 * 1024);
    diskChart->setScaleUnit(1024.0 * 1024);
    charts_ = {cpuChart, memoryChart, diskChart};
    for (UsageChart* chart : std::as_const(charts_)) layout->addWidget(chart, 2);

    auto* processesTitle = new QLabel(tr("Processes it runs (git, ssh…)"), this);
    QFont f = processesTitle->font();
    f.setBold(true);
    processesTitle->setFont(f);
    layout->addWidget(processesTitle);
    processes_ = new QTreeWidget(this);
    processes_->setObjectName(QStringLiteral("resourceProcesses"));
    processes_->setRootIsDecorated(false);
    processes_->setColumnCount(4);
    processes_->setHeaderLabels({tr("Name"), tr("PID"), tr("CPU"), tr("Memory")});
    processes_->header()->setStretchLastSection(false);
    processes_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) processes_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    processes_->setAccessibleName(tr("Processes PlumaCode runs"));
    layout->addWidget(processes_, 1);

    statusBar_ = new QCheckBox(tr("Show CPU and memory in the status bar"), this);
    connect(statusBar_, &QCheckBox::toggled, this, [this](bool on) {
        if (toggle_) toggle_(on);
    });
    layout->addWidget(statusBar_);

    connect(sampler, &ResourceSampler::sampled, this, &ResourceMonitor::refresh);
}

void ResourceMonitor::setStatusBarShown(bool shown) {
    const QSignalBlocker block(statusBar_);
    statusBar_->setChecked(shown);
}

void ResourceMonitor::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!sampling_) {
        sampling_ = true;
        ResourceSampler::instance()->acquire();
    }
    refresh();
}

void ResourceMonitor::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (sampling_) {
        sampling_ = false;
        ResourceSampler::instance()->release();
    }
}

void ResourceMonitor::refresh() {
    if (!isVisible()) return;
    auto* sampler = ResourceSampler::instance();
    const auto& history = sampler->history();
    const ResourceSample& s = sampler->last();
    const int cores = std::max(1, QThread::idealThreadCount());

    double cpuNow = 0, cpuPeak = 0, cpuSum = 0, memoryPeak = 0;
    for (const ResourceSampler::Point& p : history) {
        cpuPeak = std::max(cpuPeak, p.cpu);
        cpuSum += p.cpu;
        memoryPeak = std::max(memoryPeak, double(p.memory));
    }
    if (!history.empty()) cpuNow = history.back().cpu;
    const double cpuAverage = history.empty() ? 0 : cpuSum / double(history.size());
    cpu_->setText(tr("%1 now, %2 on average, %3 at most (100% = one of %4 cores). Since it started: %5 of CPU; its processes %6.")
                      .arg(percent(cpuNow), percent(cpuAverage), percent(cpuPeak))
                      .arg(cores)
                      .arg(tr("%1 s").arg(double(std::max<qint64>(0, s.cpuNs)) / 1e9, 0, 'f', 1))
                      .arg(tr("%1 s").arg(double(sampler->childrenCpuNs()) / 1e9, 0, 'f', 1)));
    QString memory = tr("%1 now, %2 at most in these minutes").arg(formatBytes(double(std::max<qint64>(0, s.memory))), formatBytes(memoryPeak));
    if (s.resident >= 0 && s.resident != s.memory) memory += tr("; %1 resident").arg(formatBytes(double(s.resident)));
    memory_->setText(memory + u'.');
    const ResourceSampler::Point last = history.empty() ? ResourceSampler::Point{} : history.back();
    if (s.readBytes >= 0)
        disk_->setText(tr("Reading %1/s, writing %2/s. Since it started: %3 read, %4 written.")
                           .arg(formatBytes(last.readPerSecond), formatBytes(last.writePerSecond), formatBytes(double(s.readBytes)),
                                formatBytes(double(s.writeBytes))));
    else
        disk_->setText(tr("Not known on this system."));
    const qint64 limit = openFilesLimit();
    QString other = s.threads == 1 ? tr("1 thread") : tr("%1 threads").arg(std::max(0, s.threads));
    if (s.openFiles >= 0)
        other += limit > 0 ? tr(", %1 files open (of %2)").arg(s.openFiles).arg(limit) : tr(", %1 files open").arg(s.openFiles);
    other += s.children.size() == 1 ? tr(", 1 process running.") : tr(", %1 processes running.").arg(s.children.size());
    other_->setText(other);

    processes_->clear();
    for (const ResourceSampler::Child& c : sampler->children()) {
        auto* item = new QTreeWidgetItem(processes_);
        item->setText(0, c.name);
        item->setText(1, QString::number(c.pid));
        item->setText(2, percent(c.cpu));
        item->setText(3, formatBytes(double(c.memory)));
        for (int col = 1; col < 4; ++col) item->setTextAlignment(col, Qt::AlignRight | Qt::AlignVCenter);
    }
    for (UsageChart* chart : std::as_const(charts_)) chart->update();
}

QString ResourceMonitor::summaryText() const {
    return QStringList{cpu_->text(), memory_->text(), disk_->text(), other_->text()}.join(u'\n');
}

}  // namespace plumacode
