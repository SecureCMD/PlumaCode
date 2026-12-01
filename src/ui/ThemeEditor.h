// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// T-01 to T-08, T-14: a tool to change the theme while seeing the result. Every part of the
// theme is in a list (the editor, the syntax colours, the window, the fonts, the Markdown
// preview); choosing one gives a colour picker (with the 16 VGA colours and those of the
// theme), a font or a number; each change shows at once in every window. Undo, Redo and
// Discard work within it. Saving writes a user theme file: a theme from a file is changed in
// place, only the values that changed (its comments stay); a built-in theme is saved as a new
// file that lists only what differs from it.

#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <optional>

#include "core/Theme.h"

class QCheckBox;
class QColorDialog;
class QDoubleSpinBox;
class QFontComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

class ThemeEditor : public QWidget {
    Q_OBJECT

public:
    // One thing the theme sets, at `path` in the theme file ({"editor", "background"}).
    struct Entry {
        enum class Kind { Colour, Bool, Font, Number };
        QString group;
        QString label;
        QStringList path;
        Kind kind = Kind::Colour;
        std::function<QVariant(const plumacode::Theme&)> get;
        std::function<void(plumacode::Theme&, const QVariant&)> set;
    };

    explicit ThemeEditor(QWidget* parent = nullptr);

    // Starts editing `theme`, the one in use: from `file` (a user theme), or built in (`file`
    // empty; `builtinName` "dos", "light" or "dark").
    void start(const plumacode::Theme& theme, const QString& file, const QString& builtinName,
               std::optional<bool> systemDark = std::nullopt);
    const plumacode::Theme& theme() const { return history_[at_]; }
    const plumacode::Theme& original() const { return history_.first(); }
    bool isModified() const;
    QString file() const { return file_; }

    // The entries, and changing one as the user does (tests too).
    const QList<Entry>& entries() const { return entries_; }
    void setValue(const QStringList& path, const QVariant& value);
    QVariant value(const QStringList& path) const;
    // T-05: selects the entry of `path` in the list (after "What Is This?").
    void selectEntry(const QStringList& path);
    QStringList selectedPath() const;

    // T-06.
    void undo();
    void redo();
    bool canUndo() const { return at_ > 0; }
    bool canRedo() const { return at_ + 1 < history_.size(); }
    void discard();

    // T-12: the theme as one file to share (only what differs from its built-in base), and
    // the text such a file has. False with `error` if it cannot be written.
    bool exportTo(const QString& path, QString* error);
    QByteArray standaloneText(const QString& name) const;

    // T-09: text and background whose contrast is under 4.5:1 (WCAG AA): the text entry's path,
    // the ratio, and the colour nearest to it that reaches 4.5:1 on that background.
    struct LowContrast {
        QStringList text;
        QStringList background;
        double ratio = 0;
        plumacode::Rgb suggestion = 0;
    };
    QList<LowContrast> lowContrast() const;
    static double contrast(plumacode::Rgb a, plumacode::Rgb b);
    // Gives the chosen entry the suggested colour, if it has too little contrast.
    void improveContrast();

    // T-07, T-08: writes the theme. A user theme's file is changed in place; a built-in one is
    // written as `folder`/themes/<name>.jsonc. Returns the file, or "" with `error`.
    QString save(const QString& folder, const QString& name, QString* error);

    QTreeWidget* list() const { return list_; }
    QColorDialog* colourPicker() const { return colour_; }
    // The name of a VGA colour, or "" (T-14: screen readers say "light cyan", not "#55FFFF").
    static QString vgaName(plumacode::Rgb rgb);
    // Text for a value: "#55FFFF (light cyan)", "Bold", a font, a number.
    static QString describe(const Entry& entry, const QVariant& value);

signals:
    // The theme changed (each change, undo, redo, discard): every window shows it.
    void previewChanged(const plumacode::Theme& theme);
    // T-05: the next click in a window chooses the entry of what is under it.
    void whatIsThisRequested();
    // "Save" from the panel: the window asks for a name if needed and saves.
    void saveRequested();
    void closeRequested();
    // T-12: the window asks where, then exports or imports.
    void exportRequested();
    void importRequested();

private:
    void buildEntries();
    void fillList();
    void refreshItems();
    void showEditor();
    void push(const plumacode::Theme& theme);
    void flash(const Entry& entry);
    const Entry* entryOf(const QStringList& path) const;
    const Entry* currentEntry() const;

    QList<Entry> entries_;
    QList<plumacode::Theme> history_{plumacode::Theme()};
    qsizetype at_ = 0;
    QString file_;
    QString builtinName_;
    std::optional<bool> systemDark_;  // T-11: the variant of the file being shown
    bool updating_ = false;

    QLabel* title_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QStackedWidget* editors_ = nullptr;
    QColorDialog* colour_ = nullptr;
    QCheckBox* check_ = nullptr;
    QFontComboBox* font_ = nullptr;
    QDoubleSpinBox* number_ = nullptr;
    QPushButton* undo_ = nullptr;
    QPushButton* redo_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* improve_ = nullptr;
    QLabel* warning_ = nullptr;
    QTimer* flashTimer_ = nullptr;
    int flashStep_ = 0;
};
