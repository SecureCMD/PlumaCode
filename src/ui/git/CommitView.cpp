// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/git/CommitView.h"

#include <algorithm>

#include <QDateTime>
#include <QHeaderView>
#include <QSplitter>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "ui/git/DiffView.h"

using namespace plumacode;

namespace {

// The first line the commit changed, in the new version (after a removal: the line after it).
int firstChange(const plumacode::gitparse::FileDiff& f) {
    for (const plumacode::gitparse::Hunk& h : f.hunks) {
        int next = std::max(1, h.newStart);
        for (const plumacode::gitparse::DiffLine& l : h.lines) {
            if (l.kind == plumacode::gitparse::DiffLine::Kind::Added) return l.newLine;
            if (l.kind == plumacode::gitparse::DiffLine::Kind::Removed) return next;
            if (l.newLine > 0) next = l.newLine + 1;
        }
    }
    return 0;
}

}  // namespace

CommitView::CommitView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* split = new QSplitter(Qt::Vertical, this);
    header_ = new QTextBrowser(split);
    header_->setObjectName(QStringLiteral("commitHeader"));
    header_->setOpenLinks(false);
    header_->setFrameShape(QFrame::NoFrame);
    files_ = new QTreeWidget(split);
    files_->setObjectName(QStringLiteral("commitFiles"));
    files_->setColumnCount(4);
    files_->setHeaderHidden(true);
    files_->setRootIsDecorated(false);
    files_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    // The path takes the room; the lines added and removed, together at the right.
    files_->header()->setStretchLastSection(false);
    files_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    files_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    files_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    files_->setAccessibleName(tr("Files changed in the commit"));
    diff_ = new DiffView(split);
    split->addWidget(header_);
    split->addWidget(files_);
    split->addWidget(diff_);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 0);
    split->setStretchFactor(2, 1);
    split->setSizes({150, 120, 480});
    split->setChildrenCollapsible(false);
    layout->addWidget(split);

    connect(header_, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        if (url.scheme() == u"commit") emit commitLinkActivated(url.path());
    });
    connect(files_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item) showFile(item->data(0, Qt::UserRole).toInt());
    });
    connect(diff_, &DiffView::openRequested, this, &CommitView::openRequested);
    // GT-46: a double click (or Return) on a file opens it in the editor, as it is now, at its
    // first change in the commit.
    connect(files_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (item && !item->text(1).isEmpty()) emit openRequested(item->text(1), item->data(0, Qt::UserRole + 1).toInt());
    });
    connect(diff_, &DiffView::optionsChanged, this, [this] {
        if (!oid_.isEmpty()) showCommit(oid_);
    });
    clear();
}

void CommitView::setRepository(GitRepository* repository) { repository_ = repository; }

void CommitView::setAppearance(const Theme& theme, const QString& fontFamily, double fontSize) {
    theme_ = theme;
    diff_->setAppearance(theme, fontFamily, fontSize);
}

void CommitView::clear() {
    oid_.clear();
    header_->setHtml(QStringLiteral("<p>%1</p>").arg(tr("Choose a commit to see it.").toHtmlEscaped()));
    files_->clear();
    diff_->clear();
}

void CommitView::showCommit(const QString& oid) {
    if (!repository_) return;
    const bool same = oid == oid_;
    const QString keepFile = same && files_->currentItem() ? files_->currentItem()->text(1) : QString();
    oid_ = oid;
    const int request = ++request_;
    loading_ = true;
    GitRepository::DiffOptions options;
    options.context = diff_->context();
    options.ignoreWhitespace = diff_->ignoreWhitespace();
    const QPointer<CommitView> self(this);
    repository_->commitDetail(oid, options, [self, request, keepFile](const GitRepository::CommitDetail& d) {
        if (!self || request != self->request_) return;
        self->loading_ = false;
        self->detail_ = d;
        if (!d.error.isEmpty()) {
            self->header_->setPlainText(d.error);
            self->files_->clear();
            self->diff_->clear();
            return;
        }
        const gitlog::Commit& c = d.commit;
        auto when = [](qint64 t) { return QLocale().toString(QDateTime::fromSecsSinceEpoch(t), QLocale::LongFormat).toHtmlEscaped(); };
        QString html = QStringLiteral("<p><b>%1</b></p>").arg(c.subject.toHtmlEscaped());
        const QString body = d.message.section(u'\n', 1).trimmed();
        if (!body.isEmpty()) html += QStringLiteral("<p style='white-space:pre-wrap'>%1</p>").arg(body.toHtmlEscaped());
        html += QStringLiteral("<table cellspacing='2'>");
        auto row = [&html](const QString& label, const QString& value) {
            html += QStringLiteral("<tr><td style='color:gray;padding-right:8px'>%1</td><td>%2</td></tr>").arg(label.toHtmlEscaped(), value);
        };
        row(tr("Commit"), QStringLiteral("<tt>%1</tt>").arg(c.oid));
        row(tr("Author"), QStringLiteral("%1 &lt;%2&gt;, %3").arg(c.author.toHtmlEscaped(), c.email.toHtmlEscaped(), when(c.date)));
        if (d.committer != c.author || d.commitDate != c.date)
            row(tr("Committed by"), QStringLiteral("%1, %2").arg(d.committer.toHtmlEscaped(), when(d.commitDate)));
        QStringList parents;
        for (const QString& p : c.parents) parents << QStringLiteral("<a href='commit:%1'><tt>%2</tt></a>").arg(p, p.left(7));
        row(c.parents.size() > 1 ? tr("Parents") : tr("Parent"), parents.isEmpty() ? tr("none (the first commit)") : parents.join(QStringLiteral(", ")));
        if (!c.refs.isEmpty()) row(tr("Labels"), c.refs.join(QStringLiteral(", ")).toHtmlEscaped());
        if (!d.diff.isEmpty()) {
            int added = 0, removed = 0;
            for (const gitparse::FileDiff& f : d.diff) {
                added += f.addedLines();
                removed += f.removedLines();
            }
            const Theme::Editor& e = self->theme_.editor;
            row(tr("Changes"), (d.diff.size() == 1 ? tr("1 file") : tr("%1 files").arg(d.diff.size())) +
                                   QStringLiteral(", <span style='color:%1'>+%2</span> <span style='color:%3'>\u2212%4</span>")
                                       .arg(QColor::fromRgb(e.diffAdded).name()).arg(added)
                                       .arg(QColor::fromRgb(e.diffDeleted).name()).arg(removed));
        }
        html += QStringLiteral("</table>");
        if (c.parents.size() > 1) html += QStringLiteral("<p style='color:gray'>%1</p>").arg(tr("A merge: its changes against the first parent.").toHtmlEscaped());
        self->header_->setHtml(html);

        const QSignalBlocker block(self->files_);
        self->files_->clear();
        QTreeWidgetItem* chosen = nullptr;
        for (int i = 0; i < d.diff.size(); ++i) {
            const gitparse::FileDiff& f = d.diff[i];
            const char letter = f.added() ? 'A' : f.deleted() ? 'D' : f.renamed ? 'R' : 'M';
            auto* item = new QTreeWidgetItem(self->files_);
            item->setText(0, QString(QChar(letter)));
            const Theme::Editor& e = self->theme_.editor;
            item->setForeground(0, QColor::fromRgb(letter == 'A' ? e.diffAdded : letter == 'D' ? e.diffDeleted : e.diffModified));
            item->setText(1, f.path());
            if (f.renamed) item->setToolTip(1, tr("Renamed from %1").arg(f.oldPath));
            // The lines it adds and removes, as GitHub shows them.
            if (!f.binary) {
                const int added = f.addedLines(), removed = f.removedLines();
                item->setText(2, QStringLiteral("+%1").arg(added));
                item->setText(3, QStringLiteral("\u2212%1").arg(removed));
                item->setForeground(2, QColor::fromRgb(e.diffAdded));
                item->setForeground(3, QColor::fromRgb(e.diffDeleted));
                item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
                item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
                item->setToolTip(2, added == 1 ? tr("1 line added") : tr("%1 lines added").arg(added));
                item->setToolTip(3, removed == 1 ? tr("1 line removed") : tr("%1 lines removed").arg(removed));
            }
            item->setData(0, Qt::UserRole, i);
            // GT-46: where a double click opens it: its first change in this commit.
            item->setData(0, Qt::UserRole + 1, f.deleted() ? 0 : firstChange(f));
            if (f.path() == keepFile) chosen = item;
        }
        if (!chosen && self->files_->topLevelItemCount() > 0) chosen = self->files_->topLevelItem(0);
        if (chosen) {
            self->files_->setCurrentItem(chosen);
            self->showFile(chosen->data(0, Qt::UserRole).toInt());
        } else {
            self->diff_->showMessage({}, tr("The commit changes no files."));
        }
    });
}

void CommitView::showFile(int index) {
    if (index < 0 || index >= detail_.diff.size()) return;
    const gitparse::FileDiff& f = detail_.diff[index];
    diff_->showDiff(f.path(), {f}, detail_.truncated && index == detail_.diff.size() - 1);
}
