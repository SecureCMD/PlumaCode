// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/HexEditor.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QFontDatabase>
#include <QProgressDialog>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "ui/HexInspector.h"
#include "ui/HexView.h"

namespace hextools = plumacode::hextools;

HexEditor::HexEditor(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    view_ = new HexView(this);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(0);
    top->addWidget(view_, 1);
    inspector_ = new HexInspector(view_, this);  // HX-11
    top->addWidget(inspector_);
    layout->addLayout(top, 1);
    setFocusProxy(view_);

    message_ = new QLabel(this);
    message_->hide();

    // Find.
    findBar_ = new QWidget(this);
    findBar_->setObjectName(QStringLiteral("hexFindBar"));
    auto* find = new QHBoxLayout(findBar_);
    find->setContentsMargins(6, 4, 6, 4);
    findField_ = new QLineEdit(findBar_);
    findField_->setAccessibleName(tr("Find"));
    findField_->setPlaceholderText(tr("Find bytes"));
    hex_ = new QCheckBox(tr("He&x"), findBar_);
    hex_->setToolTip(tr("Hex digits (4D 5A) rather than text"));
    matchCase_ = new QCheckBox(tr("Match &Case"), findBar_);
    auto* previous = new QPushButton(tr("&Previous"), findBar_);
    auto* next = new QPushButton(tr("&Next"), findBar_);
    find->addWidget(findField_, 1);
    find->addWidget(hex_);
    find->addWidget(matchCase_);
    find->addWidget(previous);
    find->addWidget(next);
    layout->addWidget(findBar_);
    findBar_->hide();
    connect(next, &QPushButton::clicked, this, [this] { findNext(true); });
    connect(previous, &QPushButton::clicked, this, [this] { findNext(false); });
    connect(hex_, &QCheckBox::toggled, this, [this](bool hex) { matchCase_->setEnabled(!hex); });
    connect(findField_, &QLineEdit::textEdited, this, [this] { message_->hide(); });
    findField_->installEventFilter(this);

    // Go to offset.
    goToBar_ = new QWidget(this);
    goToBar_->setObjectName(QStringLiteral("hexGoToBar"));
    auto* go = new QHBoxLayout(goToBar_);
    go->setContentsMargins(6, 4, 6, 4);
    goToField_ = new QLineEdit(goToBar_);
    goToField_->setAccessibleName(tr("Go to offset"));
    go->addWidget(new QLabel(tr("Offset:"), goToBar_));
    go->addWidget(goToField_, 1);
    layout->addWidget(goToBar_);
    goToBar_->hide();
    goToField_->installEventFilter(this);
    connect(goToField_, &QLineEdit::returnPressed, this, &HexEditor::goTo);

    // HX-14: fill, insert and the operations, with their pattern.
    bytesBar_ = new QWidget(this);
    bytesBar_->setObjectName(QStringLiteral("hexBytesBar"));
    auto* bytes = new QHBoxLayout(bytesBar_);
    bytes->setContentsMargins(6, 4, 6, 4);
    bytesTool_ = new QComboBox(bytesBar_);
    bytesTool_->setAccessibleName(tr("Operation"));
    bytesTool_->addItem(tr("Fill with"), int(BytesTool::Fill));
    bytesTool_->addItem(tr("Insert"), int(BytesTool::Insert));
    bytesTool_->addItem(tr("XOR with"), int(BytesTool::Xor));
    bytesTool_->addItem(tr("AND with"), int(BytesTool::And));
    bytesTool_->addItem(tr("OR with"), int(BytesTool::Or));
    bytesTool_->addItem(tr("Add"), int(BytesTool::Add));
    bytesTool_->addItem(tr("Subtract"), int(BytesTool::Subtract));
    bytesCount_ = new QLineEdit(bytesBar_);
    bytesCount_->setAccessibleName(tr("How many bytes"));
    bytesCount_->setPlaceholderText(tr("16 or 0x10"));
    bytesCount_->setMaximumWidth(fontMetrics().horizontalAdvance(QStringLiteral("0x00000000000")));
    bytesCountLabel_ = new QLabel(tr("bytes of"), bytesBar_);
    bytesPattern_ = new QLineEdit(bytesBar_);
    bytesPattern_->setAccessibleName(tr("Bytes"));
    bytesPattern_->setPlaceholderText(tr("Bytes in hex: 00, or DE AD BE EF (repeated)"));
    auto* apply = new QPushButton(tr("&Apply"), bytesBar_);
    bytes->addWidget(bytesTool_);
    bytes->addWidget(bytesCount_);
    bytes->addWidget(bytesCountLabel_);
    bytes->addWidget(bytesPattern_, 1);
    bytes->addWidget(apply);
    layout->addWidget(bytesBar_);
    bytesBar_->hide();
    auto showCount = [this] {
        const bool insert = BytesTool(bytesTool_->currentData().toInt()) == BytesTool::Insert;
        bytesCount_->setVisible(insert);
        bytesCountLabel_->setVisible(insert);
    };
    connect(bytesTool_, &QComboBox::currentIndexChanged, this, showCount);
    showCount();
    connect(apply, &QPushButton::clicked, this, &HexEditor::applyBytesBar);
    bytesCount_->installEventFilter(this);
    bytesPattern_->installEventFilter(this);

    layout->addWidget(message_);
}

bool HexEditor::isBarOpen() const {
    return !findBar_->isHidden() || !goToBar_->isHidden() || !bytesBar_->isHidden();
}

void HexEditor::closeBar() {
    const bool had = isBarOpen();
    findBar_->hide();
    goToBar_->hide();
    bytesBar_->hide();
    message_->hide();
    if (had) view_->setFocus();
}

void HexEditor::openFind() {
    goToBar_->hide();
    bytesBar_->hide();
    message_->hide();
    // The selection, if short, as the pattern: in the form of the column it is in.
    const auto [start, end] = view_->selection();
    if (end > start && end - start <= 256) {
        const QByteArray bytes = view_->buffer().read(start, end - start);
        const bool hex = view_->pane() == HexView::Pane::Hex;
        hex_->setChecked(hex);
        findField_->setText(hex ? HexView::hexText(bytes) : QString::fromUtf8(bytes));
    } else if (findField_->text().isEmpty()) {
        hex_->setChecked(view_->pane() == HexView::Pane::Hex);
    }
    findBar_->show();
    findField_->setFocus();
    findField_->selectAll();
}

std::optional<QByteArray> HexEditor::pattern() const {
    const QString text = findField_->text();
    if (text.isEmpty()) return std::nullopt;
    if (hex_->isChecked()) return HexView::parseHex(text);
    return text.toUtf8();
}

bool HexEditor::findNext(bool forward) {
    const std::optional<QByteArray> bytes = pattern();
    if (!bytes) {
        if (!findField_->text().isEmpty()) {
            message_->setText(tr("Write whole bytes as pairs of hex digits: 4D 5A 90."));
            message_->show();
        }
        return false;
    }
    const bool found = view_->find(*bytes, forward, !hex_->isChecked() && !matchCase_->isChecked());
    message_->setText(found ? QString() : tr("Not found"));
    message_->setVisible(!found);
    return found;
}

void HexEditor::openGoTo() {
    findBar_->hide();
    bytesBar_->hide();
    message_->hide();
    goToField_->setPlaceholderText(
        tr("0 – 0x%1: 0x1F or 1Fh in hex, 31 in decimal, +16 or -16 from here").arg(QString::number(std::max<qint64>(0, view_->buffer().size() - 1), 16).toUpper()));
    goToBar_->show();
    goToField_->setFocus();
    goToField_->selectAll();
}

std::optional<qint64> HexEditor::parseOffset(const QString& text, qint64 caret) {
    QString t = text.trimmed();
    if (t.isEmpty()) return std::nullopt;
    int sign = 0;
    if (t.startsWith(u'+') || t.startsWith(u'-')) {
        sign = t.startsWith(u'-') ? -1 : 1;
        t = t.mid(1).trimmed();
    }
    bool ok = false;
    qint64 value = 0;
    if (t.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        value = t.mid(2).toLongLong(&ok, 16);
    } else if (t.endsWith(u'h', Qt::CaseInsensitive)) {
        value = t.chopped(1).trimmed().toLongLong(&ok, 16);
    } else if (t.startsWith(u'$')) {
        value = t.mid(1).toLongLong(&ok, 16);
    } else {
        value = t.toLongLong(&ok, 10);
    }
    if (!ok || value < 0) return std::nullopt;
    return sign == 0 ? value : caret + sign * value;
}

void HexEditor::goTo() {
    const std::optional<qint64> offset = parseOffset(goToField_->text(), view_->caret());
    if (!offset || *offset < 0 || *offset > view_->buffer().size()) {
        message_->setText(tr("Not an offset of this file."));
        message_->show();
        return;
    }
    closeBar();
    view_->setCaret(*offset);
}

bool HexEditor::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress && (watched == bytesPattern_ || watched == bytesCount_)) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            closeBar();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            applyBytesBar();
            return true;
        }
    }
    if (event->type() == QEvent::KeyPress && (watched == findField_ || watched == goToField_)) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            closeBar();
            return true;
        }
        if (watched == findField_ && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            findNext(!(key->modifiers() & Qt::ShiftModifier));
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// --- HX-11 ---------------------------------------------------------------------------------

void HexEditor::setInspectorVisible(bool visible) {
    inspector_->setVisible(visible);
    if (visible) inspector_->refresh();
}

bool HexEditor::isInspectorVisible() const {
    return !inspector_->isHidden();
}

// --- HX-14 ---------------------------------------------------------------------------------

void HexEditor::say(const QString& text) {
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
}

std::optional<std::pair<qint64, qint64>> HexEditor::selectedRange() {
    const auto [start, end] = view_->selection();
    if (end <= start) {
        say(tr("Select the bytes first."));
        return std::nullopt;
    }
    return std::pair{start, end};
}

void HexEditor::openBytesBar(BytesTool tool) {
    findBar_->hide();
    goToBar_->hide();
    message_->hide();
    bytesTool_->setCurrentIndex(bytesTool_->findData(int(tool)));
    bytesBar_->show();
    QLineEdit* first = tool == BytesTool::Insert ? bytesCount_ : bytesPattern_;
    if (tool == BytesTool::Insert && bytesPattern_->text().isEmpty()) bytesPattern_->setText(QStringLiteral("00"));
    first->setFocus();
    first->selectAll();
}

bool HexEditor::applyBytesBar() {
    const auto tool = BytesTool(bytesTool_->currentData().toInt());
    const std::optional<QByteArray> pattern = HexView::parseHex(bytesPattern_->text());
    if (!pattern) {
        say(tr("Write whole bytes as pairs of hex digits: 4D 5A 90."));
        return false;
    }
    bool done = false;
    switch (tool) {
    case BytesTool::Fill: done = fillSelection(*pattern); break;
    case BytesTool::Insert: {
        const QString text = bytesCount_->text().trimmed();
        const std::optional<qint64> count = text.startsWith(u'+') || text.startsWith(u'-') ? std::nullopt : parseOffset(text, 0);
        if (!count || *count <= 0) {
            say(tr("How many bytes: 16, or 0x10 in hex."));
            return false;
        }
        done = insertBytes(*count, *pattern);
        break;
    }
    case BytesTool::Xor: done = applyOperation(hextools::Operation::Xor, *pattern); break;
    case BytesTool::And: done = applyOperation(hextools::Operation::And, *pattern); break;
    case BytesTool::Or: done = applyOperation(hextools::Operation::Or, *pattern); break;
    case BytesTool::Add: done = applyOperation(hextools::Operation::Add, *pattern); break;
    case BytesTool::Subtract: done = applyOperation(hextools::Operation::Subtract, *pattern); break;
    }
    if (done) closeBar();
    return done;
}

namespace {
// Fill, the operations and the rest build the new bytes in memory.
constexpr qint64 kMaxBytes = 256 << 20;
}  // namespace

bool HexEditor::fillSelection(const QByteArray& pattern) {
    const auto range = selectedRange();
    if (!range || pattern.isEmpty()) return false;
    if (range->second - range->first > kMaxBytes) {
        say(tr("Up to 256 MB at a time."));
        return false;
    }
    return view_->replaceRange(range->first, range->second - range->first, hextools::fill(pattern, range->second - range->first));
}

bool HexEditor::insertBytes(qint64 count, const QByteArray& pattern) {
    if (count <= 0 || pattern.isEmpty()) return false;
    if (count > kMaxBytes) {
        say(tr("Up to 256 MB at a time."));
        return false;
    }
    const qint64 at = view_->hasSelection() ? view_->selection().first : view_->caret();
    return view_->replaceRange(at, 0, hextools::fill(pattern, count));
}

bool HexEditor::applyOperation(hextools::Operation operation, const QByteArray& operand) {
    const auto range = selectedRange();
    if (!range || operand.isEmpty()) return false;
    if (range->second - range->first > kMaxBytes) {
        say(tr("Up to 256 MB at a time."));
        return false;
    }
    const QByteArray bytes = view_->buffer().read(range->first, range->second - range->first);
    return view_->replaceRange(range->first, bytes.size(), hextools::apply(operation, bytes, operand));
}

bool HexEditor::reverseSelection() {
    const auto range = selectedRange();
    if (!range) return false;
    if (range->second - range->first > kMaxBytes) {
        say(tr("Up to 256 MB at a time."));
        return false;
    }
    const QByteArray bytes = view_->buffer().read(range->first, range->second - range->first);
    return view_->replaceRange(range->first, bytes.size(), hextools::reversed(bytes));
}

bool HexEditor::swapSelection(int width) {
    const auto range = selectedRange();
    if (!range) return false;
    if (range->second - range->first > kMaxBytes) {
        say(tr("Up to 256 MB at a time."));
        return false;
    }
    const QByteArray bytes = view_->buffer().read(range->first, range->second - range->first);
    const std::optional<QByteArray> out = hextools::swapped(bytes, width);
    if (!out) {
        say(tr("The selection is not a whole number of %1-bit values.").arg(width * 8));
        return false;
    }
    return view_->replaceRange(range->first, bytes.size(), *out);
}

// --- HX-15 ---------------------------------------------------------------------------------

bool HexEditor::copyAs(hextools::CodeFormat format) {
    const auto range = selectedRange();
    if (!range) return false;
    if (range->second - range->first > (16 << 20)) {
        say(tr("Up to 16 MB at a time."));
        return false;
    }
    message_->hide();
    QApplication::clipboard()->setText(hextools::codeText(format, view_->buffer().read(range->first, range->second - range->first)));
    return true;
}

// --- HX-13 ---------------------------------------------------------------------------------

std::optional<std::vector<QString>> HexEditor::checksums(qint64 start, qint64 end) {
    const qint64 total = end - start;
    if (total < (32 << 20)) return hextools::checksums(view_->buffer(), start, end);
    // Large: a progress dialog, which can cancel; being modal, nothing is edited meanwhile.
    QProgressDialog progress(tr("Computing checksums…"), tr("Cancel"), 0, 1000, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    return hextools::checksums(view_->buffer(), start, end, [&](qint64 done) {
        progress.setValue(int(done * 1000 / total));
        QApplication::processEvents();
        return !progress.wasCanceled();
    });
}

void HexEditor::showChecksums() {
    const auto [selStart, selEnd] = view_->selection();
    const bool selected = selEnd > selStart;
    const qint64 start = selected ? selStart : 0;
    const qint64 end = selected ? selEnd : view_->buffer().size();
    const std::optional<std::vector<QString>> sums = checksums(start, end);
    if (!sums) return;
    if (checksumsDialog_) checksumsDialog_->close();

    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("hexChecksums"));
    dialog->setWindowTitle(tr("Checksums"));
    auto* layout = new QVBoxLayout(dialog);
    const QString what = selected ? tr("The selection: 0x%1 to 0x%2, %n byte(s)", nullptr, int(std::min<qint64>(end - start, INT_MAX)))
                                        .arg(QString::number(start, 16).toUpper(), QString::number(end - 1, 16).toUpper())
                                  : tr("The whole document: %n byte(s)", nullptr, int(std::min<qint64>(end - start, INT_MAX)));
    layout->addWidget(new QLabel(what, dialog));
    auto* table = new QTreeWidget(dialog);
    table->setObjectName(QStringLiteral("hexChecksumsTable"));
    table->setColumnCount(2);
    table->setHeaderLabels({tr("Algorithm"), tr("Value")});
    table->setRootIsDecorated(false);
    table->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    const auto& names = hextools::allChecksums();
    for (size_t i = 0; i < names.size(); ++i) {
        auto* row = new QTreeWidgetItem(table, {hextools::checksumName(names[i]), (*sums)[i]});
        row->setFont(1, QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }
    table->setCurrentItem(table->topLevelItem(0));
    table->setMinimumWidth(QFontMetrics(QFontDatabase::systemFont(QFontDatabase::FixedFont)).horizontalAdvance(QString(130, u'0')));
    layout->addWidget(table, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QPushButton* copy = buttons->addButton(tr("&Copy"), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, table, [table] {
        if (QTreeWidgetItem* row = table->currentItem()) QApplication::clipboard()->setText(row->text(1));
    });
    connect(table, &QTreeWidget::itemDoubleClicked, table, [](QTreeWidgetItem* row) { QApplication::clipboard()->setText(row->text(1)); });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(buttons);
    checksumsDialog_ = dialog;
    dialog->show();
}
