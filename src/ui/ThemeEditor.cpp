// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/ThemeEditor.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonValue>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/Jsonc.h"

using plumacode::Rgb;
using plumacode::Theme;

namespace {

struct Vga {
    Rgb rgb;
    const char* name;
};

// The 16 colours of the VGA text mode, in their BIOS order.
const Vga kVga[] = {
    {0x000000, QT_TRANSLATE_NOOP("ThemeEditor", "black")},         {0x0000AA, QT_TRANSLATE_NOOP("ThemeEditor", "blue")},
    {0x00AA00, QT_TRANSLATE_NOOP("ThemeEditor", "green")},         {0x00AAAA, QT_TRANSLATE_NOOP("ThemeEditor", "cyan")},
    {0xAA0000, QT_TRANSLATE_NOOP("ThemeEditor", "red")},           {0xAA00AA, QT_TRANSLATE_NOOP("ThemeEditor", "magenta")},
    {0xAA5500, QT_TRANSLATE_NOOP("ThemeEditor", "brown")},         {0xAAAAAA, QT_TRANSLATE_NOOP("ThemeEditor", "light grey")},
    {0x555555, QT_TRANSLATE_NOOP("ThemeEditor", "dark grey")},     {0x5555FF, QT_TRANSLATE_NOOP("ThemeEditor", "light blue")},
    {0x55FF55, QT_TRANSLATE_NOOP("ThemeEditor", "light green")},   {0x55FFFF, QT_TRANSLATE_NOOP("ThemeEditor", "light cyan")},
    {0xFF5555, QT_TRANSLATE_NOOP("ThemeEditor", "light red")},     {0xFF55FF, QT_TRANSLATE_NOOP("ThemeEditor", "light magenta")},
    {0xFFFF55, QT_TRANSLATE_NOOP("ThemeEditor", "yellow")},        {0xFFFFFF, QT_TRANSLATE_NOOP("ThemeEditor", "white")},
};

const char* const kTokens[plumacode::kTokenKinds] = {"default", "comment",      "keyword", "string",   "number",
                                                     "operator", "preprocessor", "heading", "emphasis", "link"};

QString hex(Rgb rgb) {
    return QStringLiteral("#%1").arg(rgb, 6, 16, QLatin1Char('0')).toUpper();
}

QIcon swatch(Rgb rgb) {
    QPixmap pixmap(14, 14);
    pixmap.fill(QColor::fromRgb(rgb));
    QPainter painter(&pixmap);
    painter.setPen(Qt::gray);
    painter.drawRect(0, 0, 13, 13);
    return QIcon(pixmap);
}

QJsonValue toJson(const ThemeEditor::Entry& entry, const QVariant& value) {
    switch (entry.kind) {
    case ThemeEditor::Entry::Kind::Colour: return hex(value.value<Rgb>());
    case ThemeEditor::Entry::Kind::Bool: return value.toBool();
    case ThemeEditor::Entry::Kind::Number: return value.toDouble();
    case ThemeEditor::Entry::Kind::Font: return value.toString();
    }
    return {};
}

}  // namespace

QString ThemeEditor::vgaName(Rgb rgb) {
    for (const Vga& v : kVga)
        if (v.rgb == rgb) return tr(v.name);
    return {};
}

QString ThemeEditor::describe(const Entry& entry, const QVariant& value) {
    switch (entry.kind) {
    case Entry::Kind::Colour: {
        const QString name = vgaName(value.value<Rgb>());
        return name.isEmpty() ? hex(value.value<Rgb>()) : QStringLiteral("%1 (%2)").arg(hex(value.value<Rgb>()), name);
    }
    case Entry::Kind::Bool: return value.toBool() ? tr("Yes") : tr("No");
    case Entry::Kind::Number: return value.toDouble() == 0 ? tr("The system's") : QString::number(value.toDouble());
    case Entry::Kind::Font: return value.toString().isEmpty() ? tr("The system's") : value.toString();
    }
    return {};
}

ThemeEditor::ThemeEditor(QWidget* parent) : QWidget(parent) {
    buildEntries();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    title_ = new QLabel(this);
    title_->setWordWrap(true);
    layout->addWidget(title_);

    list_ = new QTreeWidget(this);
    list_->setColumnCount(2);
    list_->setHeaderHidden(true);
    list_->setAccessibleName(tr("Theme"));
    list_->setUniformRowHeights(true);
    list_->header()->setStretchLastSection(true);
    list_->setRootIsDecorated(true);
    layout->addWidget(list_, 1);

    // The editor of the chosen entry: a colour picker, a yes/no, a font or a number.
    editors_ = new QStackedWidget(this);
    colour_ = new QColorDialog(editors_);
    colour_->setWindowFlags(Qt::Widget);
    colour_->setOptions(QColorDialog::NoButtons | QColorDialog::DontUseNativeDialog);
    colour_->setAccessibleName(tr("Colour"));
    editors_->addWidget(colour_);
    check_ = new QCheckBox(editors_);  // its text is the entry's
    editors_->addWidget(check_);
    font_ = new QFontComboBox(editors_);
    font_->setAccessibleName(tr("Font"));
    editors_->addWidget(font_);
    number_ = new QDoubleSpinBox(editors_);
    number_->setRange(0, 200);
    number_->setDecimals(1);
    number_->setSpecialValueText(tr("The system's"));
    number_->setAccessibleName(tr("Size"));
    editors_->addWidget(number_);
    layout->addWidget(editors_);

    auto* buttons = new QHBoxLayout;
    undo_ = new QPushButton(tr("U&ndo"), this);
    redo_ = new QPushButton(tr("Re&do"), this);
    auto* whatIsThis = new QPushButton(tr("&What Is This?"), this);
    whatIsThis->setToolTip(tr("Click anything in the window to find what colours it"));
    auto* discard = new QPushButton(tr("D&iscard"), this);
    save_ = new QPushButton(tr("Save &Theme…"), this);
    auto* close = new QPushButton(tr("Cl&ose"), this);
    for (QPushButton* b : {undo_, redo_, whatIsThis, discard, save_, close}) buttons->addWidget(b);
    buttons->addStretch(1);
    layout->addLayout(buttons);

    connect(undo_, &QPushButton::clicked, this, &ThemeEditor::undo);
    connect(redo_, &QPushButton::clicked, this, &ThemeEditor::redo);
    connect(discard, &QPushButton::clicked, this, &ThemeEditor::discard);
    connect(whatIsThis, &QPushButton::clicked, this, &ThemeEditor::whatIsThisRequested);
    connect(save_, &QPushButton::clicked, this, &ThemeEditor::saveRequested);
    connect(close, &QPushButton::clicked, this, &ThemeEditor::closeRequested);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this] {
        showEditor();
        if (const Entry* e = currentEntry()) flash(*e);
    });
    connect(colour_, &QColorDialog::currentColorChanged, this, [this](const QColor& c) {
        if (const Entry* e = currentEntry(); e && !updating_) setValue(e->path, QVariant::fromValue<Rgb>(c.rgb() & 0xFFFFFF));
    });
    connect(check_, &QCheckBox::toggled, this, [this](bool on) {
        if (const Entry* e = currentEntry(); e && !updating_) setValue(e->path, on);
    });
    connect(font_, &QFontComboBox::currentFontChanged, this, [this](const QFont& f) {
        if (const Entry* e = currentEntry(); e && !updating_) setValue(e->path, f.family());
    });
    connect(number_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (const Entry* e = currentEntry(); e && !updating_) setValue(e->path, v);
    });
    flashTimer_ = new QTimer(this);
    flashTimer_->setInterval(140);
    // T-05: a colour chosen in the list blinks where it is used (inverted, twice).
    connect(flashTimer_, &QTimer::timeout, this, [this] {
        const Entry* e = currentEntry();
        if (!e || ++flashStep_ > 4) {
            flashTimer_->stop();
            emit previewChanged(theme());
            return;
        }
        Theme shown = theme();
        if (flashStep_ % 2 == 1) e->set(shown, QVariant::fromValue<Rgb>(~e->get(shown).value<Rgb>() & 0xFFFFFF));
        emit previewChanged(shown);
    });
}

void ThemeEditor::buildEntries() {
    using K = Entry::Kind;
#define PC_COLOUR(group, label, path, member)                                                                  \
    entries_.append({group, label, path, K::Colour, [](const Theme& t) { return QVariant::fromValue<Rgb>(t.member); }, \
                     [](Theme& t, const QVariant& v) { t.member = v.value<Rgb>(); }})
    const QString editor = tr("Editor");
    PC_COLOUR(editor, tr("Background"), (QStringList{"editor", "background"}), editor.background);
    PC_COLOUR(editor, tr("Text"), (QStringList{"editor", "foreground"}), editor.foreground);
    PC_COLOUR(editor, tr("Caret"), (QStringList{"editor", "caret"}), editor.caret);
    PC_COLOUR(editor, tr("Selection"), (QStringList{"editor", "selection"}), editor.selection);
    PC_COLOUR(editor, tr("Current line"), (QStringList{"editor", "currentLine"}), editor.currentLine);
    PC_COLOUR(editor, tr("Line numbers"), (QStringList{"editor", "lineNumber"}), editor.lineNumber);
    PC_COLOUR(editor, tr("Line numbers' background"), (QStringList{"editor", "lineNumberBackground"}), editor.lineNumberBackground);
    PC_COLOUR(editor, tr("Added lines"), (QStringList{"editor", "diffAdded"}), editor.diffAdded);
    PC_COLOUR(editor, tr("Modified lines"), (QStringList{"editor", "diffModified"}), editor.diffModified);
    PC_COLOUR(editor, tr("Deleted lines"), (QStringList{"editor", "diffDeleted"}), editor.diffDeleted);

    const QString syntax = tr("Syntax");
    const QString tokenNames[plumacode::kTokenKinds] = {tr("Default"),  tr("Comments"),     tr("Keywords"), tr("Strings"),
                                                        tr("Numbers"),  tr("Operators"),    tr("Preprocessor"),
                                                        tr("Headings"), tr("Emphasis"),     tr("Links")};
    for (int i = 0; i < plumacode::kTokenKinds; ++i) {
        const QString token = QString::fromLatin1(kTokens[i]);
        entries_.append({syntax, tokenNames[i], {QStringLiteral("syntax"), token, QStringLiteral("color")}, K::Colour,
                         [i](const Theme& t) {
                             const plumacode::TextStyle& s = t.syntax[size_t(i)];
                             return QVariant::fromValue<Rgb>(s.hasColor ? s.color : t.editor.foreground);
                         },
                         [i](Theme& t, const QVariant& v) {
                             t.syntax[size_t(i)].color = v.value<Rgb>();
                             t.syntax[size_t(i)].hasColor = true;
                         }});
        entries_.append({syntax, tr("%1: bold").arg(tokenNames[i]), {QStringLiteral("syntax"), token, QStringLiteral("bold")},
                         K::Bool, [i](const Theme& t) { return QVariant(t.syntax[size_t(i)].bold); },
                         [i](Theme& t, const QVariant& v) { t.syntax[size_t(i)].bold = v.toBool(); }});
        entries_.append({syntax, tr("%1: italic").arg(tokenNames[i]), {QStringLiteral("syntax"), token, QStringLiteral("italic")},
                         K::Bool, [i](const Theme& t) { return QVariant(t.syntax[size_t(i)].italic); },
                         [i](Theme& t, const QVariant& v) { t.syntax[size_t(i)].italic = v.toBool(); }});
    }

    // The window: changing any of its colours styles it (a theme without "ui" keeps the system's).
#define PC_UI(label, key)                                                                                       \
    entries_.append({window, label, {QStringLiteral("ui"), QStringLiteral(#key)}, K::Colour,                    \
                     [](const Theme& t) { return QVariant::fromValue<Rgb>(t.ui.key); },                         \
                     [](Theme& t, const QVariant& v) {                                                          \
                         t.ui.key = v.value<Rgb>();                                                             \
                         t.ui.styled = true;                                                                    \
                     }})
    const QString window = tr("Window");
    PC_UI(tr("Background"), background);
    PC_UI(tr("Text"), text);
    PC_UI(tr("Selected item"), highlight);
    PC_UI(tr("Selected item's text"), highlightText);
    PC_UI(tr("Panels and dialogs"), panel);
    PC_UI(tr("Panels' text"), panelText);
    PC_UI(tr("Text fields"), field);
    PC_UI(tr("Text fields' text"), fieldText);
    PC_UI(tr("Buttons"), button);
    PC_UI(tr("Buttons' text"), buttonText);
    PC_UI(tr("Current tab"), activeTab);
    PC_UI(tr("Current tab's text"), activeTabText);
    PC_UI(tr("Status bar"), statusBar);
    PC_UI(tr("Status bar's text"), statusBarText);
    PC_UI(tr("Menus"), menu);
    PC_UI(tr("Menus' text"), menuText);
    PC_UI(tr("Frames"), border);
    PC_UI(tr("Current group's frame"), activeBorder);
#undef PC_UI

    const QString fonts = tr("Fonts");
    entries_.append({fonts, tr("Window font"), {QStringLiteral("ui"), QStringLiteral("fontFamily")}, K::Font,
                     [](const Theme& t) { return QVariant(t.ui.fontFamily); },
                     [](Theme& t, const QVariant& v) {
                         t.ui.fontFamily = v.toString();
                         t.ui.styled = true;
                     }});
    entries_.append({fonts, tr("Window font size"), {QStringLiteral("ui"), QStringLiteral("fontSize")}, K::Number,
                     [](const Theme& t) { return QVariant(t.ui.fontSize); },
                     [](Theme& t, const QVariant& v) {
                         t.ui.fontSize = v.toDouble();
                         t.ui.styled = true;
                     }});
    entries_.append({fonts, tr("Markdown font"), {QStringLiteral("markdown"), QStringLiteral("fontFamily")}, K::Font,
                     [](const Theme& t) { return QVariant(t.markdown.fontFamily); },
                     [](Theme& t, const QVariant& v) { t.markdown.fontFamily = v.toString(); }});
    entries_.append({fonts, tr("Markdown font size"), {QStringLiteral("markdown"), QStringLiteral("fontSize")}, K::Number,
                     [](const Theme& t) { return QVariant(t.markdown.fontSize); },
                     [](Theme& t, const QVariant& v) { t.markdown.fontSize = std::max(6.0, v.toDouble()); }});
    entries_.append({fonts, tr("Markdown code font"), {QStringLiteral("markdown"), QStringLiteral("monoFontFamily")}, K::Font,
                     [](const Theme& t) { return QVariant(t.markdown.monoFontFamily); },
                     [](Theme& t, const QVariant& v) { t.markdown.monoFontFamily = v.toString(); }});

    const QString markdown = tr("Markdown preview");
#define PC_MD(label, key) PC_COLOUR(markdown, label, (QStringList{"markdown", "colors", #key}), markdown.colors.key)
    PC_MD(tr("Background"), background);
    PC_MD(tr("Text"), text);
    PC_MD(tr("Headings"), heading);
    PC_MD(tr("Markdown marks"), marker);
    PC_MD(tr("Links"), link);
    PC_MD(tr("Code background"), codeBackground);
    PC_MD(tr("Quote bar"), quoteBar);
    PC_MD(tr("Quotes' text"), quoteText);
    PC_MD(tr("Table borders"), tableBorder);
    PC_MD(tr("Table headers"), tableHeaderBackground);
    PC_MD(tr("Checkboxes"), checkbox);
    PC_MD(tr("Selection"), selection);
#undef PC_MD
#undef PC_COLOUR
}

void ThemeEditor::start(const Theme& theme, const QString& file, const QString& builtinName) {
    history_ = {theme};
    at_ = 0;
    file_ = file;
    builtinName_ = builtinName;
    title_->setText(file.isEmpty() ? tr("Theme: %1 (built in: saving makes a theme of your own)").arg(theme.name)
                                   : tr("Theme: %1 (%2)").arg(theme.name, QDir::toNativeSeparators(file)));
    // T-04: the 16 VGA colours in the picker's own colours, the theme's in its basic ones.
    for (int i = 0; i < 16; ++i) QColorDialog::setCustomColor(i, QColor::fromRgb(kVga[i].rgb));
    QList<Rgb> used;
    for (const Entry& e : std::as_const(entries_))
        if (e.kind == Entry::Kind::Colour && !used.contains(e.get(theme).value<Rgb>())) used.append(e.get(theme).value<Rgb>());
    for (int i = 0; i < 48 && i < used.size(); ++i) QColorDialog::setStandardColor(i, QColor::fromRgb(used[i]));
    fillList();
}

void ThemeEditor::fillList() {
    updating_ = true;
    list_->clear();
    QHash<QString, QTreeWidgetItem*> groups;
    for (qsizetype i = 0; i < entries_.size(); ++i) {
        const Entry& e = entries_[i];
        QTreeWidgetItem*& group = groups[e.group];
        if (!group) {
            group = new QTreeWidgetItem(list_, {e.group});
            group->setFlags(Qt::ItemIsEnabled);
            group->setExpanded(true);
        }
        auto* item = new QTreeWidgetItem(group, {e.label});
        item->setData(0, Qt::UserRole, int(i));
    }
    list_->resizeColumnToContents(0);
    updating_ = false;
    refreshItems();
    if (QTreeWidgetItem* first = list_->topLevelItem(0); first && first->childCount() > 0) list_->setCurrentItem(first->child(0));
}

void ThemeEditor::refreshItems() {
    for (int g = 0; g < list_->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = list_->topLevelItem(g);
        for (int c = 0; c < group->childCount(); ++c) {
            QTreeWidgetItem* item = group->child(c);
            const Entry& e = entries_[item->data(0, Qt::UserRole).toInt()];
            const QVariant v = e.get(theme());
            item->setText(1, describe(e, v));
            if (e.kind == Entry::Kind::Colour) item->setIcon(1, swatch(v.value<Rgb>()));
            // T-14: what a screen reader says for the row.
            item->setData(0, Qt::AccessibleTextRole, QStringLiteral("%1: %2").arg(e.label, describe(e, v)));
        }
    }
    undo_->setEnabled(canUndo());
    redo_->setEnabled(canRedo());
    showEditor();
}

const ThemeEditor::Entry* ThemeEditor::currentEntry() const {
    const QTreeWidgetItem* item = list_->currentItem();
    if (!item || !item->data(0, Qt::UserRole).isValid()) return nullptr;
    return &entries_[item->data(0, Qt::UserRole).toInt()];
}

const ThemeEditor::Entry* ThemeEditor::entryOf(const QStringList& path) const {
    for (const Entry& e : entries_)
        if (e.path == path) return &e;
    return nullptr;
}

void ThemeEditor::showEditor() {
    const Entry* e = currentEntry();
    editors_->setEnabled(e != nullptr);
    if (!e) return;
    updating_ = true;
    const QVariant v = e->get(theme());
    switch (e->kind) {
    case Entry::Kind::Colour:
        editors_->setCurrentWidget(colour_);
        colour_->setCurrentColor(QColor::fromRgb(v.value<Rgb>()));
        break;
    case Entry::Kind::Bool:
        editors_->setCurrentWidget(check_);
        check_->setText(e->label);
        check_->setChecked(v.toBool());
        break;
    case Entry::Kind::Font:
        editors_->setCurrentWidget(font_);
        font_->setCurrentFont(QFont(v.toString()));
        break;
    case Entry::Kind::Number:
        editors_->setCurrentWidget(number_);
        number_->setValue(v.toDouble());
        break;
    }
    updating_ = false;
}

void ThemeEditor::setValue(const QStringList& path, const QVariant& value) {
    const Entry* e = entryOf(path);
    if (!e) return;
    Theme t = theme();
    e->set(t, value);
    push(t);
}

QVariant ThemeEditor::value(const QStringList& path) const {
    const Entry* e = entryOf(path);
    return e ? e->get(theme()) : QVariant();
}

void ThemeEditor::push(const Theme& theme) {
    flashTimer_->stop();
    history_.resize(at_ + 1);
    history_.append(theme);
    ++at_;
    refreshItems();
    emit previewChanged(theme);
}

void ThemeEditor::undo() {
    if (!canUndo()) return;
    --at_;
    refreshItems();
    emit previewChanged(theme());
}

void ThemeEditor::redo() {
    if (!canRedo()) return;
    ++at_;
    refreshItems();
    emit previewChanged(theme());
}

void ThemeEditor::discard() {
    history_.resize(1);
    at_ = 0;
    refreshItems();
    emit previewChanged(theme());
}

bool ThemeEditor::isModified() const {
    for (const Entry& e : entries_)
        if (e.get(theme()) != e.get(original())) return true;
    return false;
}

void ThemeEditor::selectEntry(const QStringList& path) {
    for (int g = 0; g < list_->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = list_->topLevelItem(g);
        for (int c = 0; c < group->childCount(); ++c) {
            if (entries_[group->child(c)->data(0, Qt::UserRole).toInt()].path != path) continue;
            list_->setCurrentItem(group->child(c));
            list_->scrollToItem(group->child(c));
            list_->setFocus();
            return;
        }
    }
}

QStringList ThemeEditor::selectedPath() const {
    const Entry* e = currentEntry();
    return e ? e->path : QStringList();
}

void ThemeEditor::flash(const Entry& entry) {
    if (entry.kind != Entry::Kind::Colour || updating_) return;
    flashStep_ = 0;
    flashTimer_->start();
}

QString ThemeEditor::save(const QString& folder, const QString& name, QString* error) {
    QString path = file_;
    QByteArray text;
    Theme compared;
    if (!path.isEmpty()) {
        // A user theme: its file, changed in place where the values differ (D2-4).
        QFile in(path);
        if (!in.open(QIODevice::ReadOnly)) {
            if (error) *error = in.errorString();
            return {};
        }
        text = in.readAll();
        const std::optional<Theme> before = Theme::fromJsonc(text, error);
        if (!before) return {};
        compared = *before;
    } else {
        // A built-in theme: a new file with only what differs from it.
        QString slug;
        for (const QChar c : name.trimmed().toLower()) slug += c.isLetterOrNumber() ? c : u'-';
        if (slug.isEmpty()) {
            if (error) *error = tr("The theme needs a name");
            return {};
        }
        const QString dir = folder + QStringLiteral("/themes");
        QDir().mkpath(dir);
        path = dir + u'/' + slug + QStringLiteral(".jsonc");
        for (int n = 2; QFileInfo::exists(path); ++n) path = dir + u'/' + slug + QStringLiteral("-%1.jsonc").arg(n);
        compared = builtinName_ == QLatin1String("dos")    ? Theme::dos()
                   : builtinName_ == QLatin1String("dark") ? Theme::builtin(true)
                                                           : Theme::builtin(false);
        text = QStringLiteral("// %1: a PlumaCode theme, made with the theme editor from the built-in \"%2\" theme.\n"
                              "// It lists only what it changes; the rest comes from \"%2\".\n{\n}\n")
                   .arg(name.trimmed(), builtinName_)
                   .toUtf8();
        for (const auto& [key, value] : {std::pair{QStringLiteral("dark"), QJsonValue(theme().dark)},
                                         std::pair{QStringLiteral("base"), QJsonValue(builtinName_)},
                                         std::pair{QStringLiteral("name"), QJsonValue(name.trimmed())}}) {
            if (const auto edited = plumacode::setJsoncValue(text, {key}, value)) text = *edited;
        }
    }
    const bool styleWindow = theme().ui.styled && !compared.ui.styled;
    for (const Entry& e : std::as_const(entries_)) {
        const QVariant now = e.get(theme());
        const bool windowPart = e.path.first() == QLatin1String("ui");
        if (now == e.get(compared) && !(styleWindow && windowPart)) continue;
        const std::optional<QByteArray> edited = plumacode::setJsoncValue(text, e.path, toJson(e, now));
        if (!edited) {
            if (error) *error = tr("%1 is not a JSON object").arg(QDir::toNativeSeparators(path));
            return {};
        }
        text = *edited;
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(text) != text.size() || !out.commit()) {
        if (error) *error = out.errorString();
        return {};
    }
    file_ = path;
    history_ = {theme()};
    at_ = 0;
    title_->setText(tr("Theme: %1 (%2)").arg(theme().name, QDir::toNativeSeparators(path)));
    refreshItems();
    return path;
}
