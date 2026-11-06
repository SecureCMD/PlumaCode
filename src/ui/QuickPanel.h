// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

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

    void open(const QList<Item>& items, const QString& placeholder);
    void close();
    bool isOpen() const { return !isHidden(); }

    QLineEdit* field() const { return field_; }
    // The items shown, best first.
    QList<Item> shown() const;
    int currentRow() const;

    static int maxShown() { return 200; }

signals:
    void accepted(int id);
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
    QPointer<QWidget> returnFocus_;
};
