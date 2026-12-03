// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

#include "core/TextSearch.h"
#include "search/FindInFiles.h"
#include "search/ResultFilter.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;
class QVBoxLayout;
class QTreeWidget;
class QTreeWidgetItem;

// B-05: find in every file of the open folder: what to find, where ("*.cpp, -build/") and the
// options, and the results grouped by file as they come. A click on a result (or Enter, or F4
// for the next one) opens the file there. B-21: a view of the side bar, as VS Code's Search.
// B-22: and replace: every match (after asking), those of one file, or one. B-23: filters on
// the results, one after another as `grep -v | grep -v`; replacing changes only what they show.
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
    // with `at` only those at these lines (1-based) and byte columns. Returns how many it
    // replaced, or -1 if it could not change the file. The window does it (an open document
    // is changed in its editor, with undo; another file on disk).
    using Replacer = std::function<int(const QString& path, const plumacode::TextSearch& search, const QString& replace,
                                       const std::optional<QList<std::pair<int, qsizetype>>>& at)>;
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

    // B-23: the filters on the results, applied in order to what the previous ones left. They
    // stay for the next searches until removed. addFilter() takes one as ResultFilter::parse()
    // does; false (with the reason in the status) if it says nothing or is not valid.
    bool addFilter(const QString& filter);
    void addFilter(const plumacode::ResultFilter& filter);
    // Puts the filter at `index` in the filter field: Enter changes it there (empty, removes
    // it), Esc leaves it as it was. Its menu (right-click) does it.
    void editFilter(int index);
    void cancelEdit();
    int editingFilter() const { return editing_; }
    void removeFilter(int index);
    void setFilterEnabled(int index, bool enabled);
    void clearFilters();
    const QList<plumacode::ResultFilter>& filters() const { return filters_; }
    // How many matches the filter at `index` left out of what reached it.
    int leftOutBy(int index) const { return index >= 0 && index < removed_.size() ? removed_[index] : 0; }
    QLineEdit* filterField() const { return filterField_; }
    // The matches the filters leave, of matchCount().
    int visibleCount() const { return visible_; }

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
    void updateStatus();
    QString countText() const;
    void applyFilters();
    int filterFile(QTreeWidgetItem* file);
    void showFilters();
    void updateFilterCounts();
    bool commitFilter();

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
    int searchedFiles_ = 0;
    bool complete_ = true;
    bool counting_ = false;  // the status says the results' count
    QLineEdit* filterField_ = nullptr;
    QWidget* filterList_ = nullptr;
    QVBoxLayout* filterRows_ = nullptr;
    QList<QPushButton*> filterButtons_;
    QList<QLabel*> filterCounts_;  // how many each left out
    QList<plumacode::ResultFilter> filters_;
    QList<int> removed_;  // per filter
    int visible_ = 0;
    int visibleFiles_ = 0;
    int editing_ = -1;  // the filter being edited in the field
    bool listing_ = false;
    bool waiting_ = false;  // a search waits for the folder's files
};
