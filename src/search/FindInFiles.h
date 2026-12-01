// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>

#include "core/TextSearch.h"
#include "search/FileIndexer.h"
#include "shared/PathFilter.h"

namespace plumacode {

// Sublime's "Where" field (B-05): comma-separated globs. "*.cpp" keeps only matching files,
// "-*.min.js" leaves files out, "-build/" (a trailing "/") leaves out every folder of that name.
// A glob without "/" matches a file or folder name; with "/" a path from the folder's root.
// (The Qt front end of shared::PathFilter, which the remote agent uses too.)
class PathFilter {
public:
    explicit PathFilter(const QString& where = {}) : filter_(where.toUtf8().toStdString()) {}
    bool accepts(QStringView path) const { return filter_.accepts(path.toUtf8().toStdString()); }

private:
    shared::PathFilter filter_;
};

// One match, in a line of a file.
struct LineMatch {
    int line = 0;       // 1-based
    QString text;       // the line, without its end; long lines are cut around the match ("…")
    int start = 0;      // the match in `text`
    int length = 0;
    qsizetype column = 0;  // bytes from the start of the line to the match (UTF-8)
    qsizetype bytes = 0;   // the match's length in bytes
};

struct FileMatches {
    int order = 0;  // the file's place in the request, to keep results in that order
    QString path;   // relative to the root
    QList<LineMatch> matches;
};

struct FindInFilesRequest {
    QString root;
    // Relative to root, in the order to show them. A folder on a server ("ssh://…") is
    // searched there by the agent (R-18), which lists its files itself with `filter`.
    QStringList files;
    FolderFilter filter;
    QString pattern;
    SearchOptions options;
    QString where;  // a PathFilter
    qint64 maxFileSize = 50 * 1024 * 1024;
    int maxMatches = 10000;
};

// Searches files on the thread pool (B-05): binary files and those over the size limit are
// skipped, and results come in batches as files are searched, so the first ones show at once.
// A folder on a server is searched there, with the same results (R-18).
class FindInFiles : public QObject {
    Q_OBJECT

public:
    explicit FindInFiles(QObject* parent = nullptr);
    ~FindInFiles() override;

    // Stops a search that is running and starts this one. False, with `error`, for an invalid
    // regular expression or an empty pattern.
    bool start(const FindInFilesRequest& request, QString* error = nullptr);
    void cancel();
    bool isRunning() const { return running_; }

signals:
    void found(const QList<plumacode::FileMatches>& files);
    // `searched`: files read; `complete` is false when cancelled or stopped at the limit.
    void finished(int searched, int matches, bool complete);
    // The search could not run (on a server: not connected, or the agent refused it); no
    // finished() follows.
    void failed(const QString& message);

private:
    struct State;
    void startRemote(const FindInFilesRequest& request, int search);
    void stop();
    void deliver(int search, QList<FileMatches> files);
    void done(int search);

    std::shared_ptr<State> state_;
    int search_ = 0;
    bool running_ = false;
};

}  // namespace plumacode
