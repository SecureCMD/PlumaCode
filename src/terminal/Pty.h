// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TM-01: a program (the user's shell) on a pseudo-terminal: it believes it writes to a terminal,
// and what it writes comes back here. macOS and Linux (forkpty).

#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>

class QSocketNotifier;
class QTimer;

namespace plumacode {

class Pty : public QObject {
    Q_OBJECT

public:
    explicit Pty(QObject* parent = nullptr);
    // Hangs the program up (SIGHUP to its process group, as closing a terminal window does).
    ~Pty() override;

    // `program` with `arguments` in `directory`, with the environment `environment` (each
    // "NAME=value"), on a terminal of `rows` × `columns`. False and `error` if it cannot.
    bool start(const QString& program, const QStringList& arguments, const QString& directory,
               const QStringList& environment, int rows, int columns, QString* error = nullptr);
    bool isRunning() const { return pid_ > 0 && !finished_; }
    qint64 pid() const { return pid_; }
    // Typed (keys, pastes): sent in order, as fast as the program reads it.
    void write(const QByteArray& bytes);
    void resize(int rows, int columns);
    // The program the terminal runs now (the shell, or what it started in front: vim, git…).
    QString foregroundProgram() const;
    // TM-04: the folder the program in front (else the shell) is in; empty if unknown.
    QString currentDirectory() const;
    // Something other than the program itself is in front (a command the shell started).
    bool othersInFront() const;

    // The user's shell: $SHELL, else the account's, else /bin/sh.
    static QString userShell();

signals:
    void output(const QByteArray& bytes);
    // The program ended (and the terminal closed): its exit code, or -1 if a signal ended it.
    void finished(int exitCode);

private:
    void readSome();
    void flush();
    void reap();

    int master_ = -1;
    qint64 pid_ = 0;
    bool finished_ = false;
    QSocketNotifier* reader_ = nullptr;
    QSocketNotifier* writer_ = nullptr;
    QTimer* reaper_ = nullptr;
    QTimer* watcher_ = nullptr;  // the program's end without EOF
    QByteArray pending_;  // typed, not yet taken by the terminal
};

}  // namespace plumacode
