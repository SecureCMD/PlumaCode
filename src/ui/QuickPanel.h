// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QFrame>
#include <QList>
#include <QPointer>
#include <QString>

class QLineEdit;
class QListWidget;

// A floating panel at the top of the window: a field and a list filtered with fuzzy matching
// as one types (B-04; Goto Anything will use it too, B-03). Enter or a click accepts the
// highlighted item, Esc or clicking elsewhere closes it, and the focus goes back where it was.
class QuickPanel : public QFrame {
    Q_OBJECT

public:
    struct Item {
        QString text;    // what is matched and shown
        QString detail;  // shown on the right, dimmed (a key, a folder…)
        int id = 0;      // given back by accepted()
        int recent = 0;  // > 0: used recently, higher is more recent; ranks first
        // Where the name starts in the text, after a category or folder ("Line: Duplicate
        // Line", "src/main.cpp"): a match within the name alone ranks higher.
        int nameStart = 0;
    };

    explicit QuickPanel(QWidget* parent);
    ~QuickPanel() override;

    void open(const QList<Item>& items, const QString& placeholder);
    // New items while open (a folder listing that arrived), filtered with what is typed.
    void setItems(const QList<Item>& items);
    // Goto Anything: what follows a ":" in the field is a line ("main.cpp:42"), not part of
    // what is matched. Enter then also works with no item (":42" in the current document),
    // and accepted() gives -1.
    void setLineSuffix(bool on) { lineSuffix_ = on; }
    // What is matched: the field's text without the line suffix.
    QString query() const;
    void close();
    bool isOpen() const { return !isHidden(); }
    // Held as Atom's and VS Code's recent-file switchers are: while `modifier` is held (the
    // Ctrl of Ctrl+Tab), letting it go accepts the highlighted item. Set after open(); none
    // after close().
    void holdWith(Qt::KeyboardModifier modifier) { hold_ = modifier; }
    // Highlights the item `rows` below (above when negative), wrapping around.
    void step(int rows) { move(rows); }
    void setCurrentRow(int row);

    QLineEdit* field() const { return field_; }
    // The items shown, best first.
    QList<Item> shown() const;
    int currentRow() const;

    // Above the number of commands, so that the palette with nothing typed lists all of them
    // (with 200, the last ones, as About, were left out); Goto Anything's files stay capped.
    static int maxShown() { return 400; }

signals:
    void accepted(int id);
    // T-18: the item the arrows or the filter moved to (as one moves, the theme selector shows
    // the theme). Before accepted(), closed() comes.
    void highlighted(int id);
    void closed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void filter();
    void accept();
    void place();
    void move(int rows);

    QLineEdit* field_ = nullptr;
    QListWidget* list_ = nullptr;
    QList<Item> items_;
    QList<Item> shown_;
    // The items that matched the last query: a query that extends it only looks at these.
    QString lastPattern_;
    QList<qsizetype> candidates_;
    bool lineSuffix_ = false;
    Qt::KeyboardModifier hold_ = Qt::NoModifier;
    QPointer<QWidget> returnFocus_;
};
