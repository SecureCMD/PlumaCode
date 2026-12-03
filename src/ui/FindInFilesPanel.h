// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

#include "core/TextSearch.h"
#include "search/FindInFiles.h"

class QLabel;
class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// B-05: find in every file of the open folder: what to find, where ("*.cpp, -build/") and the
// options, and the results grouped by file as they come. A click on a result (or Enter, or F4
// for the next one) opens the file there. B-21: a view of the side bar, as VS Code's Search.
// B-22: and replace: every match (after asking), those of one file, or one.
class FindInFilesPanel : public QWidget {
    Q_OBJECT

public:
    explicit FindInFilesPanel(QWidget* parent = nullptr);

    // The folder and its files (relative paths), asked for when a search starts.
    void setSource(const QString& root, std::function<QStringList()> files);
    // The folder's files are still being listed: a search waits for filesListed().
    void setListing(bool listing) { listing_ = listing; }
    // What the folder's listing leaves out, for a folder on a server: its agent lists the files.
    void setFolderFilter(const plumacode::FolderFilter& filter) { filter_ = filter; }
    void filesListed();

    // Shows the panel with the focus in the find field; `text`, if any, becomes what to find.
    void open(const QString& text = {});
    void close();
    // Searches with what the fields say. False if there is nothing to search (no folder,
    // empty or invalid pattern), with the reason in the status.
    bool search();
    bool isSearching() const { return finder_->isRunning(); }

    // Opens the next (1) or previous (-1) result. False if there are none.
    bool showResult(int step);

    // B-22: replaces in `path` (absolute) what `search` finds with `replace`: every match, or
    // with `at` only the one at that line (1-based) and byte column. Returns how many it
    // replaced, or -1 if it could not change the file. The window does it (an open document
    // is changed in its editor, with undo; another file on disk).
    using Replacer = std::function<int(const QString& path, const plumacode::TextSearch& search, const QString& replace,
                                       std::optional<std::pair<int, qsizetype>> at)>;
    void setReplacer(Replacer replacer) { replacer_ = std::move(replacer); }
    QLineEdit* replaceField() const { return replace_; }
    // Replace All: asks in the view first (askToReplace), then replaceAll() does it.
    void askToReplace();
    bool isAskingToReplace() const;
    int replaceAll();
    // Those of one result's file (a file's row or a match's), or only that match's.
    int replaceInFile(QTreeWidgetItem* item);
    int replaceMatch(QTreeWidgetItem* match);

    QLineEdit* findField() const { return find_; }
    QLineEdit* whereField() const { return where_; }
    plumacode::SearchOptions options() const;
    void setOptions(const plumacode::SearchOptions& options);
    QTreeWidget* results() const { return results_; }
    QString status() const;
    int matchCount() const { return matches_; }

signals:
    // `column` and `bytes`: the match in the line, in UTF-8 bytes.
    void openRequested(const QString& path, int line, qsizetype column, qsizetype bytes);
    void closed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void addResults(const QList<plumacode::FileMatches>& files);
    void finished(int searched, int matches, bool complete);
    void activate(QTreeWidgetItem* item);
    void setStatus(const QString& text);

    QString root_;
    std::function<QStringList()> files_;
    plumacode::FolderFilter filter_;
    plumacode::FindInFiles* finder_ = nullptr;
    QLineEdit* find_ = nullptr;
    QLineEdit* where_ = nullptr;
    QToolButton* regex_ = nullptr;
    QToolButton* matchCase_ = nullptr;
    QToolButton* wholeWord_ = nullptr;
    QLineEdit* replace_ = nullptr;
    QToolButton* replaceAllButton_ = nullptr;
    QWidget* confirm_ = nullptr;
    QLabel* confirmText_ = nullptr;
    Replacer replacer_;
    // What the results are of (the search that found them): replacing uses it, not the fields.
    QString searchedPattern_;
    plumacode::SearchOptions searchedOptions_;
    QString note_;  // said before the next search's count ("Replaced 3 matches.")
    int replaceItems(const QList<QTreeWidgetItem*>& files, QTreeWidgetItem* onlyMatch);
    QLabel* status_ = nullptr;
    QTreeWidget* results_ = nullptr;
    QString searchedRoot_;
    int matches_ = 0;
    int fileCount_ = 0;
    bool listing_ = false;
    bool waiting_ = false;  // a search waits for the folder's files
};
