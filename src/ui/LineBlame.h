// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GT-45: who changed the caret's line last, for the status bar, as VS Code's blame there
// (git.blame.statusBarItem). The whole file is blamed once, off the GUI thread, with the text
// as it is in the editor (`git blame --contents -`), so moving the caret only looks the line up.
// Blamed again after a pause in the typing, after a save, and when the repository changes (a
// commit, a checkout). On servers too: the server's git (GT-44).

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <optional>

#include "core/GitParse.h"

class DocumentTab;
class GitRepository;
class QTimer;

class LineBlame : public QObject {
    Q_OBJECT

public:
    struct Options {
        bool enabled = true;
        QString format = QStringLiteral("${authorName} (${authorDateAgo}) · ${hashShort}");
        QString program;  // the system's git; empty: "git"
        qint64 maxBytes = 20 * 1024 * 1024;
        bool operator==(const Options&) const = default;
    };

    explicit LineBlame(QObject* parent = nullptr);

    void setOptions(const Options& options);
    void setDocument(DocumentTab* tab);
    // Blames the file again.
    void refresh();

    // The caret's line, when it is known.
    std::optional<plumacode::gitparse::BlameLine> current() const;
    // For the status bar: "" when there is nothing to show.
    QString text() const;
    QString toolTip() const;
    // The repository of the document (to show the commit).
    GitRepository* repository() const { return repository_; }

    // The template with the line's values (VS Code's variables); `now`: seconds since 1970.
    static QString format(const QString& format, const plumacode::gitparse::BlameLine& line, qint64 now);
    // "now", "5 minutes ago", "3 days ago"…
    static QString ago(qint64 seconds, qint64 now);
    // Tests: the pause before blaming again after typing.
    static void setDelay(int ms);

signals:
    // text() may have changed: the caret moved, or a blame came.
    void changed();

private:
    void contentChanged();
    void blameIn(GitRepository* repository, const QString& path, quint64 generation);
    void blamed(quint64 generation, const QList<plumacode::gitparse::BlameLine>& lines);
    void clear();
    qsizetype lineCount() const;

    Options options_;
    QPointer<DocumentTab> tab_;
    QList<QMetaObject::Connection> connections_;
    QPointer<GitRepository> repository_;
    QString repositoryOf_;     // the file repository_ was found for
    // QA-04: HEAD's commit when the file was blamed (known once the repository was read): the
    // repository's other changes (a save, `git add`) leave the lines' commits as they were.
    QString blamedHead_;
    bool blamedHeadKnown_ = false;
    QList<plumacode::gitparse::BlameLine> lines_;  // by line: lines_[n - 1] is line n
    qsizetype blamedLines_ = 0;  // the document's lines when it was blamed
    bool stale_ = false;         // typed since: lines_ holds while the lines are as many
    quint64 generation_ = 0;
    QTimer* timer_ = nullptr;
};
