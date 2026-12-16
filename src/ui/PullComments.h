// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// GH-09: the comments of the open pull request of the branch checked out, in the editor's
// margin beside their lines, as GitHub's extension for VS Code shows them. For the window's
// current document: its repository, the repository's remote on GitHub, the pull request whose
// head is the branch, and that pull request's threads on this file. GitHub numbers their lines
// in the file as it is at the pull request's head; they are moved to where those lines are now
// (the text in the editor compared with that version), and Scintilla's markers then follow the
// typing. Asked again when the branch changes, after a save, and every few minutes.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

#include "github/GitHub.h"

class DocumentTab;
class GitRepository;
class QTimer;

namespace plumacode::github {
class Session;
}

class PullComments : public QObject {
    Q_OBJECT

public:
    struct Options {
        bool enabled = true;
        QString program;  // the system's git; empty: "git"
        qint64 maxBytes = 20 * 1024 * 1024;
        bool operator==(const Options&) const = default;
    };

    explicit PullComments(QObject* parent = nullptr);
    ~PullComments() override;

    void setOptions(const Options& options);
    // The window's current document (nullptr: none).
    void setDocument(DocumentTab* tab);
    DocumentTab* document() const { return tab_; }
    // Asks GitHub again for the document's pull request and its comments.
    void refresh();

    // The pull request of the document's branch (number 0: none, or not known yet).
    plumacode::github::PullRequest pull() const;
    plumacode::github::Session* session() const;
    GitRepository* repository() const;
    // The document's path in its repository ("src/a.cpp").
    QString relativePath() const { return relative_; }

    // The threads on the document's lines, each where it is now.
    struct Placed {
        plumacode::github::Thread thread;
        int line = 0;  // 0-based, in the editor
    };
    QList<Placed> placed() const;
    QList<plumacode::github::Thread> threadsAt(int line) const;
    // The next (or previous) line with comments after (before) `line`; -1 if none. It wraps.
    int nextLine(int line, bool forward) const;
    // The threads on this file GitHub no longer places on a line (the code changed under them).
    int outdated() const { return outdated_; }

    // A reply in the thread (to its first comment), and resolving it or opening it again.
    // `done` gets GitHub's error, or "".
    using Done = std::function<void(const QString& error)>;
    void reply(qint64 threadId, const QString& body, Done done);
    void resolve(qint64 threadId, bool resolve, Done done);

    // Tests: how often GitHub is asked again.
    static void setIntervalForTesting(int ms);

signals:
    // The document's marks changed (a pull request found or gone, comments came, a reply).
    void changed();

private:
    struct Source;
    void locate();
    Source* sourceFor(GitRepository* repository);
    void freshen(Source* source, bool force);
    void fetch(Source* source);
    void place();
    void placeWith(const QByteArray& headText);
    void clearMarks();
    plumacode::github::Thread* findThread(qint64 id);

    Options options_;
    QPointer<DocumentTab> tab_;
    QList<QMetaObject::Connection> connections_;
    QHash<QString, Source*> sources_;  // by the repository's root
    Source* source_ = nullptr;         // the current document's
    QString relative_;
    // The marks put in the current document: Scintilla's handle and the thread's first comment.
    QList<std::pair<int, qint64>> marks_;
    QPointer<DocumentTab> markedTab_;
    int outdated_ = 0;
    quint64 generation_ = 0;
    QTimer* timer_ = nullptr;
};
