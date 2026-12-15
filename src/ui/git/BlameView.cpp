// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/BlameView.h"

#include <QDateTime>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "git/GitRepository.h"

using namespace plumacode;

BlameView::BlameView(GitRepository* repository, const QString& path, int line, QWidget* parent)
    : QWidget(parent, Qt::Window), repository_(repository), path_(path) {
    setObjectName(QStringLiteral("gitBlame"));
    if (repository) repository->hold(this);  // QA-02
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Blame — %1").arg(path));
    resize(1000, 700);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    title_ = new QLabel(tr("Reading who changed each line of %1…").arg(path), this);
    title_->setContentsMargins(8, 6, 8, 6);
    layout->addWidget(title_);
    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("gitBlameList"));
    list_->setColumnCount(5);
    list_->setHeaderLabels({tr("Commit"), tr("Author"), tr("Date"), tr("Line"), tr("Text")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setAllColumnsShowFocus(true);
    for (int c = 0; c < 4; ++c) list_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    list_->header()->setStretchLastSection(true);
    list_->setAccessibleName(tr("Lines and who changed them"));
    layout->addWidget(list_, 1);
    connect(list_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString oid = item->data(0, Qt::UserRole).toString();
        if (!oid.isEmpty() && !oid.startsWith(QLatin1String("0000000"))) emit commitRequested(oid);
    });
    if (!repository) return;
    const QPointer<BlameView> self(this);
    repository->blame(path, [self, line](const QList<gitparse::BlameLine>& lines, const QString& error) {
        if (!self) return;
        self->loaded_ = true;
        self->lines_ = lines;
        if (!error.isEmpty()) {
            self->title_->setText(error);
            return;
        }
        self->title_->setText(tr("%1: who changed each line last. Double-click a line to see its commit.").arg(self->path_));
        const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        QString previous;
        QTreeWidgetItem* chosen = nullptr;
        // Alternate shades for each run of lines from one commit, to see where they change.
        bool shade = false;
        for (const gitparse::BlameLine& l : lines) {
            auto* item = new QTreeWidgetItem(self->list_);
            const bool first = l.oid != previous;
            if (first) shade = !shade;
            previous = l.oid;
            if (first) {
                item->setText(0, l.uncommitted() ? tr("not committed") : l.oid.left(7));
                item->setText(1, l.author);
                item->setText(2, QDateTime::fromSecsSinceEpoch(l.date).toString(QStringLiteral("yyyy-MM-dd")));
            }
            item->setText(3, QString::number(l.line));
            item->setText(4, QString::fromUtf8(l.text).replace(u'\t', QStringLiteral("    ")));
            item->setFont(0, fixed);
            item->setFont(4, fixed);
            item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
            const QString tip = l.uncommitted() ? tr("Not committed yet") : tr("%1 %2\n%3, %4").arg(l.oid.left(7), l.summary, l.author,
                                                                                                     QDateTime::fromSecsSinceEpoch(l.date).toString());
            for (int c = 0; c < 5; ++c) item->setToolTip(c, tip);
            item->setData(0, Qt::UserRole, l.oid);
            if (shade) {
                QColor back = self->list_->palette().color(QPalette::AlternateBase);
                for (int c = 0; c < 5; ++c) item->setBackground(c, back);
            }
            if (l.line == line) chosen = item;
        }
        if (chosen) {
            self->list_->setCurrentItem(chosen);
            self->list_->scrollToItem(chosen, QAbstractItemView::PositionAtCenter);
        }
    });
}
