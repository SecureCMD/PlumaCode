// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/LineBlame.h"

#include <QDateTime>
#include <QLocale>
#include <QTimer>

#include <Scintilla.h>

#include "core/TextFile.h"
#include "editor/EditorView.h"
#include "fs/Paths.h"
#include "git/GitRepository.h"
#include "git/GitRunner.h"
#include "ui/DocumentTab.h"

using plumacode::gitparse::BlameLine;

namespace {

int delayMs = 500;

}  // namespace

void LineBlame::setDelay(int ms) {
    delayMs = ms;
}

LineBlame::LineBlame(QObject* parent) : QObject(parent) {
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &LineBlame::refresh);
}

void LineBlame::setOptions(const Options& options) {
    if (options == options_) return;
    const bool reblame = options.enabled != options_.enabled || options.program != options_.program || options.maxBytes != options_.maxBytes;
    options_ = options;
    if (reblame) refresh();
    else emit changed();
}

void LineBlame::setDocument(DocumentTab* tab) {
    if (tab == tab_) return;
    for (const QMetaObject::Connection& c : connections_) disconnect(c);
    connections_.clear();
    tab_ = tab;
    if (tab) {
        connections_ << connect(tab, &DocumentTab::caretMoved, this, &LineBlame::changed)
                     << connect(tab, &DocumentTab::loadFinished, this, &LineBlame::refresh)
                     << connect(tab, &DocumentTab::documentReplaced, this, &LineBlame::refresh)
                     << connect(tab, &DocumentTab::saveFinished, this, &LineBlame::refresh)
                     << connect(tab, &QObject::destroyed, this, [this] { setDocument(nullptr); });
        // Text typed or removed (contentChanged comes for the margin's marks too).
        if (EditorView* editor = tab->editor())
            connections_ << connect(editor, &ScintillaEditBase::modified, this, [this](Scintilla::ModificationFlags type, auto...) {
                if (int(type) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) contentChanged();
            });
    }
    refresh();
}

void LineBlame::clear() {
    ++generation_;
    timer_->stop();
    lines_.clear();
    blamedLines_ = 0;
    stale_ = false;
    emit changed();
}

qsizetype LineBlame::lineCount() const {
    return tab_ && tab_->editor() ? tab_->editor()->lineCount() : 0;
}

void LineBlame::contentChanged() {
    // The lines it has hold while there are as many (the line typed in shows its old commit until
    // the next blame, a moment later); a line added or removed moves them: nothing until then.
    stale_ = true;
    timer_->start(delayMs);
    emit changed();
}

void LineBlame::refresh() {
    timer_->stop();
    const quint64 generation = ++generation_;
    DocumentTab* tab = tab_;
    if (!options_.enabled || !tab || tab->isUntitled() || tab->isImage() || !tab->editor()) {
        lines_.clear();
        stale_ = false;
        emit changed();
        return;
    }
    const QString path = tab->path();
    // QA-04: the same file: its repository is known (asking git for it again each time ran
    // `rev-parse` before every blame).
    if (repository_ && path == repositoryOf_) {
        blameIn(repository_, path, generation);
        return;
    }
    const QPointer<LineBlame> self(this);
    GitRepository::find(plumacode::paths::parent(path), options_.program, this, [self, generation, path](GitRepository* repository, const QString&) {
        if (!self || generation != self->generation_ || !self->tab_ || self->tab_->path() != path) return;
        self->blameIn(repository, path, generation);
    });
}

void LineBlame::blameIn(GitRepository* repository, const QString& path, quint64 generation) {
    const QString relative = repository ? repository->relativePath(path) : QString();
    if (relative.isEmpty()) {
        blamed(generation, {});
        return;
    }
    const QPointer<LineBlame> self(this);
    if (repository_ != repository) {
        if (repository_) {
            disconnect(repository_, nullptr, this, nullptr);
            repository_->release(this);
        }
        repository_ = repository;
        repository->hold(this);  // QA-02
        // A commit, a checkout, a reset: the lines' commits change.
        connect(repository, &GitRepository::changed, this, [this] {
            if (blamedHeadKnown_ && repository_ && repository_->status().oid == blamedHead_) return;
            timer_->start(delayMs);
        });
    }
    repositoryOf_ = path;
    blamedHeadKnown_ = repository->loaded();
    blamedHead_ = repository->status().oid;
    // The text as it is in the editor, in the file's encoding and line endings, so lines not
    // saved yet are "not committed yet" and the others keep their commits.
    QStringList arguments{QStringLiteral("blame"), QStringLiteral("--porcelain")};
    QByteArray input;
    if (tab_->isModified()) {
        const QByteArray content = tab_->content();
        if (content.size() > options_.maxBytes) {
            blamed(generation, {});
            return;
        }
        if (auto bytes = plumacode::encodeText(QString::fromUtf8(content), tab_->format())) {
            input = *bytes;
            arguments << QStringLiteral("--contents") << QStringLiteral("-");
        }
    }
    const qsizetype lines = lineCount();
    arguments << QStringLiteral("--") << relative;
    repository->runner()->read(arguments, [self, generation, lines](const GitRunner::Result& r) {
        if (!self || generation != self->generation_) return;
        self->blamedLines_ = lines;
        self->blamed(generation, r.ok() ? plumacode::gitparse::parseBlame(r.out) : QList<BlameLine>());
    }, QStringLiteral("line-blame-%1").arg(quintptr(this)), input);
}

void LineBlame::blamed(quint64 generation, const QList<BlameLine>& lines) {
    if (generation != generation_) return;
    lines_.clear();
    for (const BlameLine& line : lines) {
        if (line.line < 1) continue;
        if (lines_.size() < line.line) lines_.resize(line.line);
        lines_[line.line - 1] = line;
    }
    stale_ = false;
    emit changed();
}

std::optional<BlameLine> LineBlame::current() const {
    if (!options_.enabled || !tab_ || tab_->isHexView() || tab_->isMarkdownView() || tab_->isImagePreview()) return std::nullopt;
    if (stale_ && lineCount() != blamedLines_) return std::nullopt;
    const int line = tab_->caretLine();
    if (line < 1 || line > lines_.size() || lines_[line - 1].oid.isEmpty()) return std::nullopt;
    return lines_[line - 1];
}

QString LineBlame::text() const {
    const std::optional<BlameLine> line = current();
    if (!line) return {};
    if (line->uncommitted()) return tr("Not Committed Yet");
    return format(options_.format, *line, QDateTime::currentSecsSinceEpoch());
}

QString LineBlame::toolTip() const {
    const std::optional<BlameLine> line = current();
    if (!line) return {};
    if (line->uncommitted()) return tr("This line has changes that are not in a commit yet.");
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const QString date = QLocale().toString(QDateTime::fromSecsSinceEpoch(line->date), QLocale::LongFormat);
    QString tip = QStringLiteral("<b>%1</b>").arg(line->author.toHtmlEscaped());
    if (!line->authorEmail.isEmpty()) tip += QStringLiteral(" &lt;%1&gt;").arg(line->authorEmail.toHtmlEscaped());
    tip += QStringLiteral(", %1 (%2)").arg(ago(line->date, now).toHtmlEscaped(), date.toHtmlEscaped());
    tip += QStringLiteral("<br><br>%1").arg(line->summary.toHtmlEscaped());
    tip += QStringLiteral("<br><br><code>%1</code> · %2").arg(line->oid.left(8), tr("Click to show the commit").toHtmlEscaped());
    return tip;
}

QString LineBlame::ago(qint64 seconds, qint64 now) {
    const qint64 d = std::max<qint64>(0, now - seconds);
    const qint64 minute = 60, hour = 60 * minute, day = 24 * hour, week = 7 * day, month = 30 * day, year = 365 * day;
    if (d < minute) return tr("now");
    if (d < hour) return d < 2 * minute ? tr("1 minute ago") : tr("%1 minutes ago").arg(d / minute);
    if (d < day) return d < 2 * hour ? tr("1 hour ago") : tr("%1 hours ago").arg(d / hour);
    if (d < week) return d < 2 * day ? tr("1 day ago") : tr("%1 days ago").arg(d / day);
    if (d < month) return d < 2 * week ? tr("1 week ago") : tr("%1 weeks ago").arg(d / week);
    if (d < year) return d < 2 * month ? tr("1 month ago") : tr("%1 months ago").arg(d / month);
    return d < 2 * year ? tr("1 year ago") : tr("%1 years ago").arg(d / year);
}

QString LineBlame::format(const QString& format, const BlameLine& line, qint64 now) {
    QString out = format;
    const QString date = QLocale().toString(QDateTime::fromSecsSinceEpoch(line.date), QLocale::ShortFormat);
    const std::pair<const char*, QString> values[] = {
        {"${authorName}", line.author},
        {"${authorEmail}", line.authorEmail},
        {"${authorDateAgo}", ago(line.date, now)},
        {"${authorDate}", date},
        {"${hashShort}", line.oid.left(8)},
        {"${hash}", line.oid},
        {"${subject}", line.summary},
    };
    for (const auto& [name, value] : values) out.replace(QLatin1String(name), value);
    return out;
}
