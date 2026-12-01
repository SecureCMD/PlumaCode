// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HexEditor's tools that make other bytes of the selection or the file: HX-28 (decompress,
// decode, compress, encode), HX-29 (XOR keys), HX-33 (files and patches).

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QPlainTextEdit>
#include <QFile>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/ByteBuffer.h"
#include "core/HexPatches.h"
#include "core/HexRecords.h"
#include "core/HexYara.h"
#include "ui/HexEditor.h"
#include "ui/HexInspector.h"
#include "ui/HexView.h"

using namespace plumacode;

namespace {

constexpr qint64 kMaxFile = qint64(512) << 20;

// What a byte array looks like as text: printable ASCII, else a dot.
QString preview(QByteArrayView bytes) {
    QString out;
    out.reserve(bytes.size());
    for (const char c : bytes) out += (uchar(c) >= 0x20 && uchar(c) < 0x7F) ? QChar::fromLatin1(c) : QChar(u'·');
    return out;
}

}  // namespace

// --- HX-28 ---------------------------------------------------------------------------------

std::optional<std::pair<qint64, qint64>> HexEditor::selectionOrAll() {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return std::nullopt;
    }
    auto [start, end] = view_->selection();
    if (end <= start) {
        start = 0;
        end = view_->buffer().size();
    }
    if (end - start > kMaxFile) {
        say(tr("Up to 512 MB at a time."));
        return std::nullopt;
    }
    return std::pair{start, end};
}

std::optional<QByteArray> HexEditor::convert(std::optional<codecs::Codec> codec, bool decode, codecs::Codec* used) {
    const auto range = selectionOrAll();
    if (!range) return std::nullopt;
    const QByteArray bytes = view_->buffer().read(range->first, range->second - range->first);
    if (!codec) codec = codecs::detect(bytes);
    if (!codec) {
        say(tr("The first bytes are not zlib, gzip, xz or LZMA."));
        return std::nullopt;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const codecs::Result r = decode ? codecs::decode(*codec, bytes) : codecs::encode(*codec, bytes);
    QApplication::restoreOverrideCursor();
    if (!r.ok()) {
        say(r.error);
        return std::nullopt;
    }
    if (used) *used = *codec;
    say(tr("%1: %2 bytes became %3.").arg(codecs::codecName(*codec), QLocale().toString(bytes.size()), QLocale().toString(r.bytes.size())));
    return r.bytes;
}

// --- HX-29 ---------------------------------------------------------------------------------

std::vector<hextools::XorKey> HexEditor::findXorKeys(const QByteArray& plaintext, int maxLength) {
    const auto range = selectionOrAll();
    if (!range) return {};
    // A sample is enough to find the key, and keeps this quick on large files.
    const qint64 length = std::min<qint64>(range->second - range->first, 16 << 20);
    const QByteArray bytes = view_->buffer().read(range->first, length);
    std::vector<hextools::XorKey> keys =
        plaintext.isEmpty() ? hextools::singleByteXorKeys(bytes, 16) : hextools::xorKeysForPlaintext(bytes, plaintext, maxLength, 20);
    // As they line up with the file's start, so that they work on any range.
    for (hextools::XorKey& k : keys) {
        k.key = hextools::alignKey(k.key, (k.key.size() - range->first % k.key.size()) % k.key.size());
        if (k.offset >= 0) k.offset += range->first;
    }
    if (keys.empty()) say(tr("No key gives that text."));
    return keys;
}

bool HexEditor::applyXorKey(const QByteArray& key) {
    if (key.isEmpty()) return false;
    const auto range = selectionOrAll();
    if (!range) return false;
    const QByteArray bytes = view_->buffer().read(range->first, range->second - range->first);
    // The key lines up with the file's start.
    return view_->replaceRange(range->first, bytes.size(),
                               hextools::apply(hextools::Operation::Xor, bytes, hextools::alignKey(key, range->first)));
}

void HexEditor::showXorKeys() {
    if (needsAll([this] { showXorKeys(); })) return;
    if (xorDialog_) {
        xorDialog_->raise();
        xorDialog_->activateWindow();
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("hexXorKeys"));
    dialog->setWindowTitle(tr("Find XOR Key"));
    auto* layout = new QVBoxLayout(dialog);
    const auto [selStart, selEnd] = view_->selection();
    layout->addWidget(new QLabel(selEnd > selStart ? tr("In the selected bytes.") : tr("In the whole document."), dialog));
    auto* single = new QRadioButton(tr("&One byte: the keys that make the most text"), dialog);
    auto* known = new QRadioButton(tr("&Known text, with a key of up to"), dialog);
    single->setChecked(true);
    auto* length = new QSpinBox(dialog);
    length->setRange(1, 64);
    length->setValue(16);
    length->setSuffix(tr(" bytes"));
    auto* text = new QLineEdit(dialog);
    text->setObjectName(QStringLiteral("hexXorText"));
    text->setPlaceholderText(tr("Text you expect in the decrypted bytes, such as a word or a header"));
    text->setEnabled(false);
    auto* knownRow = new QHBoxLayout;
    knownRow->addWidget(known);
    knownRow->addWidget(length);
    knownRow->addStretch(1);
    layout->addWidget(single);
    layout->addLayout(knownRow);
    layout->addWidget(text);
    connect(known, &QRadioButton::toggled, text, &QLineEdit::setEnabled);
    connect(known, &QRadioButton::toggled, text, [text](bool on) {
        if (on) text->setFocus();
    });
    auto* list = new QTreeWidget(dialog);
    list->setObjectName(QStringLiteral("hexXorList"));
    list->setRootIsDecorated(false);
    list->setHeaderLabels({tr("Key"), tr("Text"), tr("Found at"), tr("Decrypted")});
    list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    list->setMinimumSize(640, 240);
    layout->addWidget(list, 1);
    auto* note = new QLabel(dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QPushButton* find = buttons->addButton(tr("&Find"), QDialogButtonBox::ActionRole);
    QPushButton* apply = buttons->addButton(tr("&XOR with the Key"), QDialogButtonBox::ActionRole);
    apply->setEnabled(false);
    layout->addWidget(buttons);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);

    auto run = [this, single, text, length, list, note, mono] {
        list->clear();
        if (!single->isChecked() && text->text().size() < 2) {
            note->setText(tr("Type at least 2 characters of the text."));
            return;
        }
        const std::vector<hextools::XorKey> keys = findXorKeys(single->isChecked() ? QByteArray() : text->text().toUtf8(), length->value());
        const auto range = selectionOrAll();
        const qint64 from = range ? range->first : 0;
        const QByteArray sample = view_->buffer().read(from, 48);
        for (const hextools::XorKey& k : keys) {
            const QByteArray aligned = hextools::alignKey(k.key, from);
            const QByteArray decoded = hextools::apply(hextools::Operation::Xor, sample, aligned);
            auto* item = new QTreeWidgetItem(list, {HexView::hexText(k.key), QLocale().toString(k.score * 100, 'f', 0) + QLatin1Char('%'),
                                                    k.offset >= 0 ? QStringLiteral("0x") + view_->offsetText(k.offset) : QString(),
                                                    preview(decoded)});
            item->setData(0, Qt::UserRole, k.key);
            item->setFont(0, mono);
            item->setFont(3, mono);
        }
        if (list->topLevelItemCount()) list->setCurrentItem(list->topLevelItem(0));
        note->setText(keys.empty() ? tr("No key gives that text.")
                                   : tr("The keys line up with the start of the file. “Decrypted” shows the first bytes with each key."));
    };
    connect(find, &QPushButton::clicked, dialog, run);
    connect(text, &QLineEdit::returnPressed, dialog, run);
    connect(list, &QTreeWidget::currentItemChanged, apply, [apply](QTreeWidgetItem* item) { apply->setEnabled(item); });
    connect(apply, &QPushButton::clicked, dialog, [this, list, note] {
        if (QTreeWidgetItem* item = list->currentItem()) {
            if (applyXorKey(item->data(0, Qt::UserRole).toByteArray())) note->setText(tr("Done: Undo puts the bytes back."));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    xorDialog_ = dialog;
    dialog->show();
}

// --- HX-33 ---------------------------------------------------------------------------------

bool HexEditor::insertFile(const QString& path) {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        say(tr("Could not read %1: %2").arg(path, file.errorString()));
        return false;
    }
    if (file.size() > kMaxFile) {
        say(tr("Up to 512 MB at a time."));
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.isEmpty()) {
        say(tr("The file is empty."));
        return false;
    }
    // In place of the selection, else at the caret.
    const auto [start, end] = view_->selection();
    const qint64 at = end > start ? start : view_->caret();
    if (!view_->replaceRange(at, end > start ? end - start : 0, bytes)) return false;
    say(tr("Inserted %1 bytes.").arg(QLocale().toString(bytes.size())));
    return true;
}

bool HexEditor::saveSelection(const QString& path) {
    const auto [start, end] = view_->selection();
    if (end <= start) {
        say(tr("Select the bytes first."));
        return false;
    }
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return false;
    }
    return writeFile(path, view_->buffer().read(start, end - start));
}

bool HexEditor::writeFile(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        say(tr("Could not write %1: %2").arg(path, file.errorString()));
        return false;
    }
    say(tr("Wrote %1 bytes to %2.").arg(QLocale().toString(bytes.size()), path));
    return true;
}

bool HexEditor::exportPatch(const QString& path, patches::Format format) {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return false;
    }
    const std::vector<ByteBuffer::Span> spans = view_->buffer().spans();
    const bool unchanged = spans.empty() ? view_->buffer().originalSize() == 0
                                         : spans.size() == 1 && !spans[0].added && spans[0].start == 0 &&
                                               spans[0].length == view_->buffer().originalSize();
    if (unchanged) {
        say(tr("Nothing has changed since the file was opened."));
        return false;
    }
    const patches::Result r = patches::create(view_->buffer(), format);
    if (!r.ok()) {
        say(r.error);
        return false;
    }
    return writeFile(path, r.bytes);
}

bool HexEditor::applyPatch(const QString& path) {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        say(tr("Could not read %1: %2").arg(path, file.errorString()));
        return false;
    }
    const QByteArray patch = file.read(kMaxFile);
    const QByteArray current = view_->buffer().bytes();
    const patches::Result r = patches::apply(current, patch);
    if (!r.ok()) {
        say(r.error);
        return false;
    }
    // One undo step; the caret stays.
    const qint64 caret = view_->caret();
    if (!view_->replaceRange(0, current.size(), r.bytes, false)) return false;
    view_->setCaret(std::min<qint64>(caret, view_->buffer().size()));
    say(tr("Patched: %1 bytes, from %2.").arg(QLocale().toString(r.bytes.size()), QLocale().toString(current.size())));
    return true;
}

// --- HX-32 ---------------------------------------------------------------------------------

void HexEditor::setRecordsSource(const QString& path, records::Format format, std::optional<quint64> start) {
    recordsPath_ = path;
    recordsFormat_ = format;
    recordsStart_ = start;
}

bool HexEditor::exportRecords(const QString& path, records::Format format) {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return false;
    }
    if (view_->buffer().size() > kMaxFile) {
        say(tr("Up to 512 MB at a time."));
        return false;
    }
    const records::WriteResult r = records::write(format, view_->buffer().bytes(), view_->baseAddress(), recordsStart_);
    if (!r.ok()) {
        say(r.error);
        return false;
    }
    return writeFile(path, r.text);
}

// --- HX-34 ---------------------------------------------------------------------------------

bool HexEditor::loadCharTable(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        say(tr("Could not read %1: %2").arg(path, file.errorString()));
        return false;
    }
    QString error;
    std::optional<hextools::CharTable> table = hextools::parseCharTable(file.read(4 << 20), &error);
    if (!table) {
        say(error);
        return false;
    }
    const auto count = table->decode.size();
    view_->setCharTable(std::make_shared<const hextools::CharTable>(std::move(*table)), path);
    say(tr("Character table with %1 entries.").arg(count));
    return true;
}

std::optional<std::vector<hextools::RelativeMatch>> HexEditor::relativeSearch(const QString& text, qint64 limit) {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return std::nullopt;
    }
    std::unique_ptr<QProgressDialog> progress;
    const qint64 size = view_->buffer().size();
    auto step = [&](qint64 at) {
        if (size < (32 << 20)) return true;
        if (!progress) {
            progress = std::make_unique<QProgressDialog>(tr("Searching…"), tr("Cancel"), 0, 1000, this);
            progress->setWindowModality(Qt::WindowModal);
            progress->setMinimumDuration(300);
        }
        progress->setValue(int(at * 1000 / size));
        return !progress->wasCanceled();
    };
    return hextools::relativeSearch(view_->buffer(), text, limit, step);
}

bool HexEditor::useRelativeTable(const QString& text, int shift) {
    view_->setCharTable(std::make_shared<const hextools::CharTable>(hextools::relativeTable(text, shift)));
    return true;
}

void HexEditor::showRelativeSearch() {
    if (needsAll([this] { showRelativeSearch(); })) return;
    if (relativeDialog_) {
        relativeDialog_->raise();
        relativeDialog_->activateWindow();
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("hexRelativeSearch"));
    dialog->setWindowTitle(tr("Relative Search"));
    auto* layout = new QVBoxLayout(dialog);
    auto* explain = new QLabel(tr("Finds text in an encoding you do not know, when its letters are in alphabetical order: "
                                  "the bytes must differ from each other as the letters do. Type a word you expect, "
                                  "such as a name in a game."),
                               dialog);
    explain->setWordWrap(true);
    layout->addWidget(explain);
    auto* text = new QLineEdit(dialog);
    text->setObjectName(QStringLiteral("hexRelativeText"));
    text->setPlaceholderText(tr("A word of 3 letters or more, as LINK or Hello"));
    layout->addWidget(text);
    auto* list = new QTreeWidget(dialog);
    list->setObjectName(QStringLiteral("hexRelativeList"));
    list->setRootIsDecorated(false);
    list->setHeaderLabels({tr("Offset"), tr("Letters"), tr("Text with that table")});
    list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->setMinimumSize(560, 220);
    layout->addWidget(list, 1);
    auto* note = new QLabel(dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QPushButton* find = buttons->addButton(tr("&Find"), QDialogButtonBox::ActionRole);
    QPushButton* use = buttons->addButton(tr("&Use as Character Table"), QDialogButtonBox::ActionRole);
    use->setEnabled(false);
    layout->addWidget(buttons);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);

    auto run = [this, text, list, note, mono] {
        list->clear();
        const QString word = text->text();
        if (word.size() < 3) {
            note->setText(tr("Type at least 3 letters."));
            return;
        }
        const auto found = relativeSearch(word, 1000);
        if (!found) return;
        for (const hextools::RelativeMatch& m : *found) {
            const hextools::CharTable table = hextools::relativeTable(word, m.shift);
            const QChar first = word.at(0).isLower() ? u'a' : word.at(0).isDigit() ? u'0' : u'A';
            const QString letters = QStringLiteral("%1 = %2").arg(first).arg(uchar((first.unicode() + m.shift) & 0xFF), 2, 16, QLatin1Char('0')).toUpper();
            auto* item = new QTreeWidgetItem(list, {QStringLiteral("0x") + view_->offsetText(m.offset), letters,
                                                    hextools::tableDecode(table, view_->buffer().read(m.offset, 40))});
            item->setData(0, Qt::UserRole, m.offset);
            item->setData(1, Qt::UserRole, m.shift);
            item->setFont(0, mono);
            item->setFont(2, mono);
        }
        if (list->topLevelItemCount()) list->setCurrentItem(list->topLevelItem(0));
        note->setText(found->empty() ? tr("Not found.") : tr("Matches: %1. Enter or a double-click goes to one.").arg(found->size()));
    };
    connect(find, &QPushButton::clicked, dialog, run);
    connect(text, &QLineEdit::returnPressed, dialog, run);
    auto go = [this, text](QTreeWidgetItem* item) {
        if (!item) return;
        const qint64 at = item->data(0, Qt::UserRole).toLongLong();
        view_->select(at, at + text->text().toUcs4().size());
    };
    connect(list, &QTreeWidget::itemActivated, dialog, go);
    connect(list, &QTreeWidget::currentItemChanged, use, [use](QTreeWidgetItem* item) { use->setEnabled(item); });
    connect(use, &QPushButton::clicked, dialog, [this, list, text, note] {
        if (QTreeWidgetItem* item = list->currentItem()) {
            useRelativeTable(text->text(), item->data(1, Qt::UserRole).toInt());
            note->setText(tr("The text column uses that table now (Edit → Bytes → Show → No Character Table goes back)."));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    relativeDialog_ = dialog;
    dialog->show();
}

// --- HX-27 ---------------------------------------------------------------------------------

namespace {

// The rules last used, for the next time the window opens (in any document).
QString& lastRules() {
    static QString rules = QStringLiteral(
        "rule Example\n"
        "{\n"
        "    strings:\n"
        "        $text = \"hello\" nocase\n"
        "        $hex = { 4D 5A ?? 00 }\n"
        "    condition:\n"
        "        any of them\n"
        "}\n");
    return rules;
}

constexpr qint64 kMaxYara = qint64(64) << 20;

}  // namespace

std::optional<std::vector<yara::RuleResult>> HexEditor::runYara(const QString& rules) {
    lastRules() = rules;  // also when they fail: to be fixed the next time
    yara::Error error;
    const std::optional<yara::Rules> compiled = yara::Rules::compile(rules, &error);
    if (!compiled) {
        say(tr("Line %1: %2").arg(error.line).arg(error.message));
        return std::nullopt;
    }
    const auto range = selectionOrAll();
    if (!range) return std::nullopt;
    if (range->second - range->first > kMaxYara) {
        say(tr("Up to 64 MB at a time: select part of the file."));
        return std::nullopt;
    }
    const QByteArray bytes = view_->buffer().read(range->first, range->second - range->first);
    std::unique_ptr<QProgressDialog> progress;
    std::optional<std::vector<yara::RuleResult>> results = compiled->scan(bytes, [&](int permille) {
        if (bytes.size() < (4 << 20)) return true;
        if (!progress) {
            progress = std::make_unique<QProgressDialog>(tr("Scanning…"), tr("Cancel"), 0, 1000, this);
            progress->setWindowModality(Qt::WindowModal);
            progress->setMinimumDuration(300);
        }
        progress->setValue(permille);
        return !progress->wasCanceled();
    });
    if (!results) return std::nullopt;
    // Offsets in the file, not in the range.
    for (yara::RuleResult& r : *results)
        for (yara::StringMatch& m : r.matches) m.offset += range->first;
    int matched = 0;
    for (const yara::RuleResult& r : *results) matched += r.matched;
    say(tr("Rules that match: %1 of %2.").arg(matched).arg(results->size()));
    return results;
}

int HexEditor::bookmarkYara(const std::vector<yara::RuleResult>& results) {
    QList<hextools::Bookmark> marks = view_->bookmarks();
    int added = 0;
    int colour = 0;
    for (const yara::RuleResult& r : results) {
        if (!r.matched) continue;
        for (const yara::StringMatch& m : r.matches) {
            if (added >= 1000) break;
            marks.append({m.offset, m.length, colour % hextools::kBookmarkColours, QStringLiteral("%1: %2").arg(r.name, m.id)});
            ++added;
        }
        ++colour;
    }
    std::sort(marks.begin(), marks.end(), [](const hextools::Bookmark& a, const hextools::Bookmark& b) { return a.start < b.start; });
    view_->setBookmarks(marks);
    return added;
}

void HexEditor::showYara() {
    if (needsAll([this] { showYara(); })) return;
    if (yaraDialog_) {
        yaraDialog_->raise();
        yaraDialog_->activateWindow();
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("hexYara"));
    dialog->setWindowTitle(tr("YARA Rules"));
    auto* layout = new QVBoxLayout(dialog);
    const auto [selStart, selEnd] = view_->selection();
    layout->addWidget(new QLabel(selEnd > selStart ? tr("In the selected bytes.") : tr("In the whole document."), dialog));
    auto* editor = new QPlainTextEdit(dialog);
    editor->setObjectName(QStringLiteral("hexYaraRules"));
    editor->setAccessibleName(tr("Rules"));
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setPlainText(lastRules());
    editor->setMinimumSize(640, 200);
    layout->addWidget(editor, 1);
    auto* list = new QTreeWidget(dialog);
    list->setObjectName(QStringLiteral("hexYaraResults"));
    list->setHeaderLabels({tr("Rule or string"), tr("Offset"), tr("Bytes")});
    list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list->setMinimumHeight(180);
    layout->addWidget(list, 1);
    auto* note = new QLabel(dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QPushButton* open = buttons->addButton(tr("&Open Rules…"), QDialogButtonBox::ActionRole);
    QPushButton* scan = buttons->addButton(tr("&Scan"), QDialogButtonBox::ActionRole);
    QPushButton* mark = buttons->addButton(tr("&Bookmark Matches"), QDialogButtonBox::ActionRole);
    mark->setEnabled(false);
    layout->addWidget(buttons);
    auto results = std::make_shared<std::vector<yara::RuleResult>>();
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);

    connect(open, &QPushButton::clicked, dialog, [dialog, editor] {
        const QString path = QFileDialog::getOpenFileName(dialog, tr("Open Rules"), {}, tr("YARA rules (*.yar *.yara);;All files (*)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) editor->setPlainText(QString::fromUtf8(file.read(4 << 20)));
    });
    connect(scan, &QPushButton::clicked, dialog, [this, editor, list, note, mark, results, mono] {
        list->clear();
        const auto found = runYara(editor->toPlainText());
        note->setText(message_->text());
        *results = found.value_or(std::vector<yara::RuleResult>{});
        mark->setEnabled(false);
        for (const yara::RuleResult& r : *results) {
            auto* rule = new QTreeWidgetItem(list, {r.name, QString(), r.matched ? tr("matches") : tr("does not match")});
            QFont bold = list->font();
            bold.setBold(r.matched);
            rule->setFont(0, bold);
            mark->setEnabled(mark->isEnabled() || (r.matched && !r.matches.empty()));
            for (size_t i = 0; i < r.matches.size() && i < 2000; ++i) {
                const yara::StringMatch& m = r.matches[i];
                auto* item = new QTreeWidgetItem(rule, {m.id, QStringLiteral("0x") + view_->offsetText(m.offset),
                                                        HexView::hexText(view_->buffer().read(m.offset, std::min<qint64>(m.length, 16))) +
                                                            (m.length > 16 ? QStringLiteral(" …") : QString())});
                item->setData(0, Qt::UserRole, m.offset);
                item->setData(1, Qt::UserRole, m.length);
                item->setFont(1, mono);
                item->setFont(2, mono);
            }
            rule->setExpanded(r.matched);
        }
    });
    connect(list, &QTreeWidget::itemActivated, dialog, [this](QTreeWidgetItem* item) {
        if (!item->parent()) return;
        const qint64 at = item->data(0, Qt::UserRole).toLongLong();
        view_->select(at, at + item->data(1, Qt::UserRole).toLongLong());
    });
    connect(mark, &QPushButton::clicked, dialog, [this, results, note] {
        note->setText(tr("Bookmarks added: %1.").arg(bookmarkYara(*results)));
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    yaraDialog_ = dialog;
    dialog->show();
}
