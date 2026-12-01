// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>

#include "core/TextSearch.h"
#include "search/FindInFiles.h"

class QLabel;
class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// B-05: find in every file of the open folder. A panel under the documents with what to find,
// where ("*.cpp, -build/") and the options, and the results grouped by file as they come.
// A click on a result (or Enter, or F4 for the next one) opens the file there.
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
    QLabel* status_ = nullptr;
    QTreeWidget* results_ = nullptr;
    QString searchedRoot_;
    int matches_ = 0;
    int fileCount_ = 0;
    bool listing_ = false;
    bool waiting_ = false;  // a search waits for the folder's files
};
