// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DG-01 to DG-04, DG-07: the change marks of one document, in the margin of each of its views.
// The lines are compared, off the GUI thread, with the file's version in git (the index: what
// `git add` left), or, for a file outside git or on a server, with the file as saved. A new
// file git does not follow has no marks. The marks follow the typing after a pause, a save, a
// reload, and the repository's changes (a commit, a checkout, `git add`).

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <atomic>
#include <memory>

class GitRepository;

#include "app/GitBase.h"
#include "core/LineDiff.h"

class DocumentTab;
class QFileSystemWatcher;
class QTimer;

class ChangeMarkers : public QObject {
    Q_OBJECT

public:
    struct Options {
        bool enabled = true;
        qint64 maxBytes = 20 * 1024 * 1024;
        git::Backend backend = git::Backend::Builtin;
        QString program;  // the system's git; empty: "git"
        bool operator==(const Options&) const = default;
    };
    enum class Base { None, Git, Saved };

    explicit ChangeMarkers(DocumentTab* tab);
    ~ChangeMarkers() override;

    void setOptions(const Options& options);
    // Reads the base again: the file was loaded or saved as another, or its repository changed.
    void refreshBase();

    Base base() const { return base_; }
    // The base is being read (from git, off the GUI thread): base() is not known yet.
    bool isReadingBase() const { return reading_; }
    const QList<plumacode::LineChange>& changes() const { return changes_; }
    // Why there are no marks now (too large, what git said), or "".
    QString note() const { return note_; }
    // DG-04: the first line of the next (or previous) change after (or before) the change at
    // `line`; -1 if there is none.
    int nextChange(int line, bool forward) const;
    // DG-09: what changed at `line` ("added", "modified", "2 lines deleted here"), or "".
    QString describe(int line) const;
    // DG-05: the change at `line` (its index in changes()), or -1; the base lines it replaces
    // (UTF-8, '\n' after each); putting them back (one step of undo).
    int changeAt(int line) const;
    // DG-13: the whole text the document is compared with (UTF-8, '\n'), if any.
    QByteArray baseText() const { return base_ == Base::None ? QByteArray() : baseText_; }
    QByteArray original(int index) const;
    bool revert(int index);

    // Tests: the pause before the marks follow the typing.
    static void setDelay(int ms);

signals:
    // New marks are shown (or the note changed).
    void updated();
    // The base is known again (read, or not needed): base() and baseText() can be asked.
    void baseReady();

private:
    void baseRead(quint64 generation, const git::Base& read, const QString& path);
    void savePoint();
    void schedule();
    void recompute();
    void apply(const QList<plumacode::LineChange>& changes);
    void clear(const QString& note);
    void watch(const QString& gitDir);

    DocumentTab* tab_;
    Options options_;
    Base base_ = Base::None;
    QByteArray baseText_;    // UTF-8, '\n'
    QByteArray savedText_;   // the text when the document was last unmodified
    bool savedTooLarge_ = false;  // it was larger than maxBytes: not kept
    bool baseKnown_ = false;
    bool reading_ = false;   // a read of the base is running
    QList<plumacode::LineChange> changes_;
    QString note_;
    QString gitNote_;        // why git could not tell, kept while the base is the saved text
    QTimer* timer_ = nullptr;
    QTimer* repoTimer_ = nullptr;
    QFileSystemWatcher* watcher_ = nullptr;
    QString gitDir_;
    // DG-11: a file on a server: the repository it is in, read again when it changes.
    QPointer<GitRepository> remoteRepository_;
    quint64 generation_ = 0;       // of the base being read
    quint64 diffGeneration_ = 0;   // of the comparison running
    std::shared_ptr<std::atomic<bool>> cancel_;
};
