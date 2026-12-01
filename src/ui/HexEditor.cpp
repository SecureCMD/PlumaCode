// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/HexEditor.h"

#include <QApplication>
#include <QSignalBlocker>
#include <QFileInfo>
#include <QFileDialog>
#include <QDir>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMouseEvent>
#include <QSpinBox>
#include <QToolTip>
#include <QPainter>
#include <QTabWidget>
#include <QTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QFontDatabase>
#include <QProgressDialog>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/HexPattern.h"
#include "ui/HexInspector.h"
#include "ui/HexDisassembly.h"
#include "ui/HexMinimap.h"
#include "ui/HexPicture.h"
#include "ui/HexView.h"

namespace hextools = plumacode::hextools;

namespace {

// HX-20: 256 bars, one a byte value, as tall as how often it is; the value and its count in a
// tooltip.
class HistogramChart : public QWidget {
public:
    HistogramChart(const hextools::Histogram& histogram, QWidget* parent) : QWidget(parent), histogram_(histogram) {
        setMouseTracking(true);
        setMinimumSize(512 + 2, 160);
        for (const qint64 n : histogram_) max_ = std::max(max_, n);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), palette().base());
        const double barWidth = (width() - 2) / 256.0;
        const QColor bar = palette().color(QPalette::Active, QPalette::Highlight);  // not grey when inactive
        for (int i = 0; i < 256; ++i) {
            if (histogram_[size_t(i)] == 0 || max_ == 0) continue;
            const int h = std::max(1, int(double(histogram_[size_t(i)]) / double(max_) * (height() - 2)));
            p.fillRect(QRectF(1 + i * barWidth, height() - 1 - h, std::max(1.0, barWidth - 0.5), h), bar);
        }
        p.setPen(palette().color(QPalette::Mid));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        const int i = std::clamp(int((event->position().x() - 1) / ((width() - 2) / 256.0)), 0, 255);
        QToolTip::showText(event->globalPosition().toPoint(),
                           HexEditor::tr("%1 (%2): %3").arg(QStringLiteral("%1").arg(i, 2, 16, QLatin1Char('0')).toUpper(),
                                                           QString::number(i), QLocale().toString(histogram_[size_t(i)])),
                           this);
    }

private:
    hextools::Histogram histogram_;
    qint64 max_ = 0;
};

}  // namespace

HexEditor::HexEditor(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    view_ = new HexView(this);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(0);
    top->addWidget(view_, 1);
    // HX-11, HX-17: the inspector and the bookmarks, in tabs at the right.
    side_ = new QTabWidget(this);
    side_->setObjectName(QStringLiteral("hexSidePanel"));
    side_->setDocumentMode(true);
    inspector_ = new HexInspector(view_, side_);
    side_->addTab(inspector_, tr("Inspector"));
    bookmarkList_ = new QTreeWidget(side_);
    bookmarkList_->setObjectName(QStringLiteral("hexBookmarks"));
    bookmarkList_->setAccessibleName(tr("Bookmarks"));
    bookmarkList_->setColumnCount(3);
    bookmarkList_->setHeaderLabels({tr("Offset"), tr("Bytes"), tr("Note")});
    bookmarkList_->setRootIsDecorated(false);
    bookmarkList_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    bookmarkList_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    bookmarkList_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    bookmarkList_->installEventFilter(this);
    side_->addTab(bookmarkList_, tr("Bookmarks"));
    // HX-20: the strings in the file.
    stringsTab_ = new QWidget(side_);
    auto* strings = new QVBoxLayout(stringsTab_);
    strings->setContentsMargins(4, 4, 4, 4);
    auto* stringsBar = new QHBoxLayout;
    stringMinimum_ = new QSpinBox(stringsTab_);
    stringMinimum_->setRange(2, 64);
    stringMinimum_->setValue(4);
    stringMinimum_->setAccessibleName(tr("Shortest string"));
    stringMinimum_->setSuffix(tr(" characters"));
    stringUtf16_ = new QCheckBox(tr("UTF-16"), stringsTab_);
    stringUtf16_->setToolTip(tr("Characters of two bytes, as Windows programs keep their texts"));
    auto* findStrings = new QPushButton(tr("&Find"), stringsTab_);
    stringsBar->addWidget(stringMinimum_);
    stringsBar->addWidget(stringUtf16_);
    stringsBar->addStretch(1);
    stringsBar->addWidget(findStrings);
    strings->addLayout(stringsBar);
    stringList_ = new QTreeWidget(stringsTab_);
    stringList_->setObjectName(QStringLiteral("hexStrings"));
    stringList_->setAccessibleName(tr("Strings"));
    stringList_->setColumnCount(2);
    stringList_->setHeaderLabels({tr("Offset"), tr("Text")});
    stringList_->setRootIsDecorated(false);
    stringList_->setUniformRowHeights(true);
    stringList_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    strings->addWidget(stringList_, 1);
    stringMessage_ = new QLabel(stringsTab_);
    stringMessage_->setWordWrap(true);
    strings->addWidget(stringMessage_);
    side_->addTab(stringsTab_, tr("Strings"));
    connect(findStrings, &QPushButton::clicked, this, &HexEditor::extractStrings);
    connect(stringList_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item) return;
        const qint64 start = item->data(0, Qt::UserRole).toLongLong();
        view_->select(start, start + item->data(1, Qt::UserRole).toLongLong());
    });
    connect(stringList_, &QTreeWidget::itemActivated, this, [this] { view_->setFocus(); });

    // HX-16: the file's structure.
    structureTab_ = new QWidget(side_);
    auto* structure = new QVBoxLayout(structureTab_);
    structure->setContentsMargins(4, 4, 4, 4);
    auto* structureBar = new QHBoxLayout;
    structureFormat_ = new QComboBox(structureTab_);
    structureFormat_->setAccessibleName(tr("Format"));
    structureFormat_->addItem(tr("As the file says"), -1);
    for (const plumacode::templates::Format f : plumacode::templates::allFormats())
        structureFormat_->addItem(plumacode::templates::formatName(f), int(f));
    structureColours_ = new QCheckBox(tr("Colours"), structureTab_);
    structureColours_->setToolTip(tr("Tint each part of the file on its bytes"));
    structureColours_->setChecked(true);
    // HX-23: a template of one's own, from anywhere.
    auto* templateButton = new QPushButton(tr("Template…"), structureTab_);
    templateButton->setToolTip(tr("Read the bytes with a template of your own (a .hexstruct file). Those in the templates folder of "
                                  "your settings and in the open folder's .plumacode/templates are listed under Format."));
    connect(templateButton, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Template"), {}, tr("Templates (*.hexstruct);;All files (*)"));
        if (!path.isEmpty()) useTemplate(path);
    });
    structureBar->addWidget(structureFormat_, 1);
    structureBar->addWidget(templateButton);
    structureBar->addWidget(structureColours_);
    structure->addLayout(structureBar);
    structureTree_ = new QTreeWidget(structureTab_);
    structureTree_->setObjectName(QStringLiteral("hexStructure"));
    structureTree_->setAccessibleName(tr("Structure"));
    structureTree_->setColumnCount(4);
    structureTree_->setHeaderLabels({tr("Part"), tr("Value"), tr("Offset"), tr("Bytes")});
    structureTree_->setUniformRowHeights(true);
    structureTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    structure->addWidget(structureTree_, 1);
    structureMessage_ = new QLabel(structureTab_);
    structureMessage_->setWordWrap(true);
    structure->addWidget(structureMessage_);
    side_->addTab(structureTab_, tr("Structure"));
    // HX-31.
    picture_ = new HexPicture(view_, side_);
    side_->addTab(picture_, tr("Image"));
    // HX-24.
    disassembly_ = new HexDisassembly(view_, side_);
    side_->addTab(disassembly_, tr("Disassembly"));
    connect(side_, &QTabWidget::currentChanged, this, [this] {
        if (side_->currentWidget() == picture_) picture_->refresh();
    });
    structureTimer_ = new QTimer(this);
    structureTimer_->setSingleShot(true);
    structureTimer_->setInterval(800);
    connect(structureTimer_, &QTimer::timeout, this, &HexEditor::readStructure);
    connect(structureFormat_, &QComboBox::currentIndexChanged, this, &HexEditor::readStructure);
    connect(structureColours_, &QCheckBox::toggled, this, &HexEditor::colourStructure);
    // A new file: read at once if its first bytes say a format (for the colours); after an edit,
    // again after a pause.
    connect(view_, &HexView::bufferReset, this, [this] {
        structureRead_ = false;
        structure_.clear();
        structureTree_->clear();
        view_->setRegions({});
        const std::optional<plumacode::templates::Format> format = plumacode::templates::detect(view_->buffer());
        side_->setTabText(side_->indexOf(structureTab_),
                          format ? tr("Structure (%1)").arg(plumacode::templates::formatName(*format)) : tr("Structure"));
        if ((format || structureFormat_->currentData().toInt() >= 0) && view_->buffer().isComplete()) structureTimer_->start(0);
    });
    connect(view_, &HexView::contentChanged, this, [this] {
        if (structureRead_) structureTimer_->start();
    });
    connect(structureTree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        // The children, made when first shown: a file can have thousands of parts.
        if (item->childCount() != 1 || !item->child(0)->data(0, Qt::UserRole).isNull()) return;
        delete item->takeChild(0);
        const auto* field = reinterpret_cast<const plumacode::templates::Field*>(item->data(0, Qt::UserRole).value<quintptr>());
        QList<QTreeWidgetItem*> children;
        for (const plumacode::templates::Field& c : field->children) children.append(structureItem(c));
        item->addChildren(children);
    });
    connect(structureTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item || item->data(0, Qt::UserRole).isNull()) return;
        const auto* field = reinterpret_cast<const plumacode::templates::Field*>(item->data(0, Qt::UserRole).value<quintptr>());
        if (field->length > 0) view_->select(field->offset, field->offset + field->length);
        else view_->setCaret(field->offset);
    });

    minimap_ = new HexMinimap(view_, this);
    top->addWidget(minimap_);
    top->addWidget(side_);
    connect(view_, &HexView::bookmarksChanged, this, &HexEditor::listBookmarks);
    // HX-18, HX-26: the lists write offsets as the view does.
    connect(view_, &HexView::offsetsChanged, this, &HexEditor::relabelOffsets);
    connect(bookmarkList_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int column) {
        if (column == 2) return;  // the note is edited
        const qint64 start = item->data(0, Qt::UserRole).toLongLong();
        view_->select(start, std::min(start + item->data(1, Qt::UserRole).toLongLong(), view_->buffer().size()));
        view_->setFocus();
    });
    connect(bookmarkList_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (listingBookmarks_ || column != 2) return;
        view_->setBookmarkNote(bookmarkList_->indexOfTopLevelItem(item), item->text(2));
    });
    layout->addLayout(top, 1);
    setFocusProxy(view_);

    message_ = new QLabel(this);
    message_->hide();

    // Find (HX-07, HX-19): a row to find, another to replace, and the list of all matches.
    findBar_ = new QWidget(this);
    findBar_->setObjectName(QStringLiteral("hexFindBar"));
    auto* bar = new QVBoxLayout(findBar_);
    bar->setContentsMargins(6, 4, 6, 4);
    bar->setSpacing(4);
    auto* find = new QHBoxLayout;
    mode_ = new QComboBox(findBar_);
    mode_->setAccessibleName(tr("Find as"));
    mode_->addItem(tr("Text"), int(FindMode::Text));
    mode_->addItem(tr("Hex"), int(FindMode::Hex));
    for (const hextools::Value value : hextools::allValues())
        if (value != hextools::Value::Utf8) mode_->addItem(HexInspector::valueName(value), int(value));
    findField_ = new QLineEdit(findBar_);
    findField_->setAccessibleName(tr("Find"));
    bigEndian_ = new QCheckBox(tr("&Big Endian"), findBar_);
    matchCase_ = new QCheckBox(tr("Match &Case"), findBar_);
    auto* previous = new QPushButton(tr("&Previous"), findBar_);
    auto* next = new QPushButton(tr("&Next"), findBar_);
    auto* all = new QPushButton(tr("Find &All"), findBar_);
    find->addWidget(mode_);
    find->addWidget(findField_, 1);
    find->addWidget(bigEndian_);
    find->addWidget(matchCase_);
    find->addWidget(previous);
    find->addWidget(next);
    find->addWidget(all);
    bar->addLayout(find);
    replaceRow_ = new QWidget(findBar_);
    auto* replace = new QHBoxLayout(replaceRow_);
    replace->setContentsMargins(0, 0, 0, 0);
    replaceField_ = new QLineEdit(replaceRow_);
    replaceField_->setAccessibleName(tr("Replace with"));
    replaceField_->setPlaceholderText(tr("Replace with (empty: remove)"));
    auto* replaceOne = new QPushButton(tr("&Replace"), replaceRow_);
    auto* replaceEvery = new QPushButton(tr("Replace A&ll"), replaceRow_);
    replace->addWidget(replaceField_, 1);
    replace->addWidget(replaceOne);
    replace->addWidget(replaceEvery);
    bar->addWidget(replaceRow_);
    replaceRow_->hide();
    results_ = new QTreeWidget(findBar_);
    results_->setObjectName(QStringLiteral("hexFindResults"));
    results_->setAccessibleName(tr("Matches"));
    results_->setColumnCount(2);
    results_->setHeaderLabels({tr("Offset"), tr("Bytes")});
    results_->setRootIsDecorated(false);
    results_->setUniformRowHeights(true);
    results_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    results_->setMaximumHeight(8 * fontMetrics().height());
    bar->addWidget(results_);
    results_->hide();
    layout->addWidget(findBar_);
    findBar_->hide();
    connect(next, &QPushButton::clicked, this, [this] { findNext(true); });
    connect(previous, &QPushButton::clicked, this, [this] { findNext(false); });
    connect(all, &QPushButton::clicked, this, &HexEditor::findAll);
    connect(replaceOne, &QPushButton::clicked, this, &HexEditor::replaceNext);
    connect(replaceEvery, &QPushButton::clicked, this, &HexEditor::replaceAll);
    connect(mode_, &QComboBox::currentIndexChanged, this, &HexEditor::modeChanged);
    connect(findField_, &QLineEdit::textEdited, this, [this] { message_->hide(); });
    connect(results_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item) return;
        const qint64 at = item->data(0, Qt::UserRole).toLongLong();
        view_->select(at, at + item->data(1, Qt::UserRole).toLongLong());
    });
    connect(results_, &QTreeWidget::itemActivated, this, [this] { view_->setFocus(); });
    findField_->installEventFilter(this);
    replaceField_->installEventFilter(this);
    modeChanged();

    // Go to offset.
    goToBar_ = new QWidget(this);
    goToBar_->setObjectName(QStringLiteral("hexGoToBar"));
    auto* go = new QHBoxLayout(goToBar_);
    go->setContentsMargins(6, 4, 6, 4);
    goToField_ = new QLineEdit(goToBar_);
    goToField_->setAccessibleName(tr("Go to offset"));
    goToLabel_ = new QLabel(tr("Offset:"), goToBar_);
    go->addWidget(goToLabel_);
    go->addWidget(goToField_, 1);
    layout->addWidget(goToBar_);
    goToBar_->hide();
    goToField_->installEventFilter(this);
    connect(goToField_, &QLineEdit::returnPressed, this, &HexEditor::goTo);

    // HX-17: a bookmark's note and colour.
    bookmarkBar_ = new QWidget(this);
    bookmarkBar_->setObjectName(QStringLiteral("hexBookmarkBar"));
    auto* mark = new QHBoxLayout(bookmarkBar_);
    mark->setContentsMargins(6, 4, 6, 4);
    bookmarkNote_ = new QLineEdit(bookmarkBar_);
    bookmarkNote_->setAccessibleName(tr("Note"));
    bookmarkNote_->setPlaceholderText(tr("A note for the bookmark (optional)"));
    bookmarkColour_ = new QComboBox(bookmarkBar_);
    bookmarkColour_->setAccessibleName(tr("Colour"));
    const QString colourNames[plumacode::hextools::kBookmarkColours] = {tr("Yellow"), tr("Green"), tr("Blue"),
                                                                        tr("Red"), tr("Purple"), tr("Orange")};
    for (int i = 0; i < plumacode::hextools::kBookmarkColours; ++i) {
        QPixmap swatch(12, 12);
        swatch.fill(QColor::fromRgb(QRgb(plumacode::hextools::bookmarkColour(i))));
        bookmarkColour_->addItem(QIcon(swatch), colourNames[i], i);
    }
    auto* add = new QPushButton(tr("Add &Bookmark"), bookmarkBar_);
    mark->addWidget(new QLabel(tr("Bookmark:"), bookmarkBar_));
    mark->addWidget(bookmarkNote_, 1);
    mark->addWidget(bookmarkColour_);
    mark->addWidget(add);
    layout->addWidget(bookmarkBar_);
    bookmarkBar_->hide();
    bookmarkNote_->installEventFilter(this);
    connect(add, &QPushButton::clicked, this, [this] {
        if (addBookmark(bookmarkNote_->text(), bookmarkColour_->currentData().toInt())) closeBar();
    });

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

    // HX-21: a file on a server read as shown.
    serverNotice_ = new QWidget(this);
    serverNotice_->setObjectName(QStringLiteral("hexServerNotice"));
    auto* notice = new QHBoxLayout(serverNotice_);
    notice->setContentsMargins(6, 4, 6, 4);
    serverNoticeText_ = new QLabel(tr("A large file on the server: its bytes are read as you go through it. Editing, finding and the "
                                      "other tools read all of it first."),
                                   serverNotice_);
    serverNoticeText_->setWordWrap(true);
    auto* readAll = new QPushButton(tr("Read &All"), serverNotice_);
    notice->addWidget(serverNoticeText_, 1);
    notice->addWidget(readAll);
    layout->insertWidget(0, serverNotice_);
    serverNotice_->hide();
    connect(readAll, &QPushButton::clicked, this, [this] { view_->whenComplete({}); });
    auto updateNotice = [this] { serverNotice_->setVisible(!view_->buffer().isComplete()); };
    connect(view_, &HexView::bufferReset, this, updateNotice);
    connect(view_, &HexView::bufferCompleted, this, updateNotice);
    connect(view_, &HexView::bufferCompleted, this, [this] {
        if (structureFormat_->currentData().toInt() >= 0 || plumacode::templates::detect(view_->buffer())) readStructure();
    });

    layout->addWidget(message_);
}

void HexEditor::setServerProgress(const QString& text) {
    serverNoticeText_->setText(text);
}

bool HexEditor::isBarOpen() const {
    return !findBar_->isHidden() || !goToBar_->isHidden() || !bytesBar_->isHidden() || !bookmarkBar_->isHidden();
}

void HexEditor::closeBar() {
    const bool had = isBarOpen();
    findBar_->hide();
    replaceRow_->hide();
    results_->clear();
    results_->hide();
    goToBar_->hide();
    bytesBar_->hide();
    bookmarkBar_->hide();
    message_->hide();
    if (had) view_->setFocus();
}

void HexEditor::openFind() {
    goToBar_->hide();
    bytesBar_->hide();
    bookmarkBar_->hide();
    replaceRow_->hide();
    message_->hide();
    // The selection, if short, as the pattern: in the form of the column it is in.
    const auto [start, end] = view_->selection();
    if (end > start && end - start <= 256) {
        const QByteArray bytes = view_->buffer().read(start, end - start);
        const bool hex = view_->pane() == HexView::Pane::Hex;
        setFindMode(int(hex ? FindMode::Hex : FindMode::Text));
        findField_->setText(hex ? HexView::hexText(bytes) : view_->decodeText(bytes));
    } else if (findField_->text().isEmpty()) {
        setFindMode(int(view_->pane() == HexView::Pane::Hex ? FindMode::Hex : FindMode::Text));
    }
    findBar_->show();
    findField_->setFocus();
    findField_->selectAll();
}

void HexEditor::openReplace() {
    openFind();
    replaceRow_->show();
}

void HexEditor::setFindMode(int mode) {
    const int index = mode_->findData(mode);
    if (index >= 0) mode_->setCurrentIndex(index);
}

int HexEditor::findMode() const {
    return mode_->currentData().toInt();
}

void HexEditor::modeChanged() {
    const int mode = findMode();
    const bool number = mode >= 0;
    bigEndian_->setVisible(number);
    matchCase_->setVisible(mode == int(FindMode::Text));
    if (mode == int(FindMode::Text)) findField_->setPlaceholderText(tr("Find text"));
    else if (mode == int(FindMode::Hex)) findField_->setPlaceholderText(tr("Find hex digits: 4D 5A, or 4D ?? 90 with ? for any digit"));
    else findField_->setPlaceholderText(tr("Find a %1 value").arg(HexInspector::valueName(hextools::Value(mode))));
    message_->hide();
}

bool HexEditor::ignoreCase() const {
    return findMode() == int(FindMode::Text) && !matchCase_->isChecked();
}

std::optional<hextools::BytePattern> HexEditor::pattern() const {
    const QString text = findField_->text();
    if (text.isEmpty()) return std::nullopt;
    const int mode = findMode();
    if (mode == int(FindMode::Hex)) return hextools::parseHexPattern(text);
    std::optional<QByteArray> bytes;
    if (mode == int(FindMode::Text)) bytes = view_->encodeText(text);
    else bytes = hextools::parseValue(hextools::Value(mode), text, bigEndian_->isChecked());
    if (!bytes || bytes->isEmpty()) return std::nullopt;
    return hextools::BytePattern{*bytes, QByteArray(bytes->size(), char(0xFF))};
}

std::optional<QByteArray> HexEditor::replacement() const {
    const QString text = replaceField_->text();
    const int mode = findMode();
    if (mode == int(FindMode::Text)) return text.isEmpty() ? QByteArray() : view_->encodeText(text);
    if (mode == int(FindMode::Hex)) return text.trimmed().isEmpty() ? std::optional<QByteArray>(QByteArray()) : HexView::parseHex(text);
    return hextools::parseValue(hextools::Value(mode), text, bigEndian_->isChecked());
}

void HexEditor::explainPattern() {
    if (findField_->text().isEmpty()) return;
    const int mode = findMode();
    if (mode == int(FindMode::Hex)) say(tr("Write whole bytes as pairs of hex digits: 4D 5A 90, or ?? for any byte."));
    else if (mode == int(FindMode::Text)) say(tr("The text column's encoding has no bytes for this text."));
    else say(tr("Not a %1 value.").arg(HexInspector::valueName(hextools::Value(mode))));
}

bool HexEditor::findNext(bool forward) {
    if (needsAll([this, forward] { findNext(forward); })) return false;
    const std::optional<hextools::BytePattern> p = pattern();
    if (!p) {
        explainPattern();
        return false;
    }
    const bool found = view_->find(p->bytes, forward, ignoreCase(), p->hasWildcards() ? p->mask : QByteArray());
    say(found ? QString() : tr("Not found"));
    return found;
}

std::vector<qint64> HexEditor::matches(const hextools::BytePattern& p, qint64 limit) const {
    std::vector<qint64> out;
    const QByteArray mask = p.hasWildcards() ? p.mask : QByteArray();
    qint64 from = 0;
    while (qint64(out.size()) < limit) {
        const std::optional<qint64> at = view_->buffer().find(p.bytes, from, true, ignoreCase(), mask);
        if (!at) break;
        out.push_back(*at);
        from = *at + p.bytes.size();
    }
    return out;
}

bool HexEditor::replaceNext() {
    if (needsAll([this] { replaceNext(); })) return false;
    const std::optional<hextools::BytePattern> p = pattern();
    if (!p) {
        explainPattern();
        return false;
    }
    const std::optional<QByteArray> with = replacement();
    if (!with) {
        say(tr("The replacement is not one: %1").arg(replaceField_->text()));
        return false;
    }
    // The selection is a match: replaced, and on to the next.
    const auto [start, end] = view_->selection();
    bool replaced = false;
    if (end - start == p->bytes.size() &&
        view_->buffer().find(p->bytes, start, true, ignoreCase(), p->hasWildcards() ? p->mask : QByteArray()) == start) {
        replaced = view_->replaceRange(start, end - start, *with, false);
        view_->setCaret(start + with->size());
    }
    const bool found = view_->find(p->bytes, true, ignoreCase(), p->hasWildcards() ? p->mask : QByteArray());
    say(found ? QString() : tr("Not found"));
    return replaced;
}

int HexEditor::replaceAll() {
    if (needsAll([this] { replaceAll(); })) return 0;
    const std::optional<hextools::BytePattern> p = pattern();
    if (!p) {
        explainPattern();
        return 0;
    }
    const std::optional<QByteArray> with = replacement();
    if (!with) {
        say(tr("The replacement is not one: %1").arg(replaceField_->text()));
        return 0;
    }
    const std::vector<qint64> at = matches(*p, std::numeric_limits<qint64>::max());
    if (at.empty()) {
        say(tr("Not found"));
        return 0;
    }
    if (!view_->replaceAll(at, p->bytes.size(), *with)) return 0;
    results_->clear();
    results_->hide();
    say(tr("Replaced: %1.").arg(QLocale().toString(qulonglong(at.size()))));
    return int(std::min<size_t>(at.size(), INT_MAX));
}

int HexEditor::findAll() {
    if (needsAll([this] { findAll(); })) return 0;
    const std::optional<hextools::BytePattern> p = pattern();
    if (!p) {
        explainPattern();
        return 0;
    }
    constexpr qint64 kLimit = 10000;
    const std::vector<qint64> at = matches(*p, kLimit + 1);
    results_->clear();
    if (at.empty()) {
        results_->hide();
        say(tr("Not found"));
        return 0;
    }
    const qint64 shown = std::min<qint64>(qint64(at.size()), kLimit);
    QList<QTreeWidgetItem*> items;
    items.reserve(shown);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (qint64 i = 0; i < shown; ++i) {
        const QByteArray bytes = view_->buffer().read(at[size_t(i)], std::min<qint64>(16, p->bytes.size()));
        QString hex = HexView::hexText(bytes);
        if (p->bytes.size() > 16) hex += QStringLiteral(" …");
        // As the offsets' column writes them (HX-18).
        const QString offset = view_->offsetText(at[size_t(i)]);
        auto* item = new QTreeWidgetItem({offsetLabel(offset), hex});
        item->setData(0, Qt::UserRole, at[size_t(i)]);
        item->setData(1, Qt::UserRole, qint64(p->bytes.size()));
        item->setFont(0, mono);
        item->setFont(1, mono);
        items.append(item);
    }
    results_->addTopLevelItems(items);
    results_->show();
    say(qint64(at.size()) > kLimit ? tr("The first %1 matches.").arg(QLocale().toString(kLimit))
                                   : tr("Matches: %1.").arg(QLocale().toString(qulonglong(at.size()))));
    return int(shown);
}

void HexEditor::openGoTo() {
    findBar_->hide();
    bytesBar_->hide();
    bookmarkBar_->hide();
    message_->hide();
    settingBase_ = false;
    goToLabel_->setText(view_->baseAddress() ? tr("Address:") : tr("Offset:"));
    goToField_->setAccessibleName(tr("Go to offset"));
    const qint64 last = std::max<qint64>(0, view_->buffer().size() - 1);
    goToField_->setPlaceholderText(
        view_->baseAddress()
            ? tr("0x%1 – 0x%2: 0x1F or 1Fh in hex, 31 in decimal, +16 or -16 from here")
                  .arg(QString::number(view_->baseAddress(), 16).toUpper(), QString::number(view_->baseAddress() + quint64(last), 16).toUpper())
            : tr("0 – 0x%1: 0x1F or 1Fh in hex, 31 in decimal, +16 or -16 from here").arg(QString::number(last, 16).toUpper()));
    goToBar_->show();
    goToField_->setFocus();
    goToField_->selectAll();
}

void HexEditor::openBaseAddress() {
    openGoTo();
    settingBase_ = true;
    goToLabel_->setText(tr("Base address:"));
    goToField_->setAccessibleName(tr("Base address"));
    goToField_->setPlaceholderText(tr("Where the file's first byte is in memory, as 0x08000000; 0 for none"));
    goToField_->setText(view_->baseAddress() ? QStringLiteral("0x") + QString::number(view_->baseAddress(), 16).toUpper() : QString());
    goToField_->selectAll();
}

std::optional<qint64> HexEditor::parseOffset(const QString& text, qint64 caret, quint64 base) {
    QString t = text.trimmed();
    if (t.isEmpty()) return std::nullopt;
    int sign = 0;
    if (t.startsWith(u'+') || t.startsWith(u'-')) {
        sign = t.startsWith(u'-') ? -1 : 1;
        t = t.mid(1).trimmed();
    }
    bool ok = false;
    quint64 value = 0;
    if (t.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        value = t.mid(2).toULongLong(&ok, 16);
    } else if (t.endsWith(u'h', Qt::CaseInsensitive)) {
        value = t.chopped(1).trimmed().toULongLong(&ok, 16);
    } else if (t.startsWith(u'$')) {
        value = t.mid(1).toULongLong(&ok, 16);
    } else {
        value = t.toULongLong(&ok, 10);
    }
    if (!ok) return std::nullopt;
    if (sign != 0) return value > quint64(std::numeric_limits<qint64>::max()) ? std::nullopt : std::optional<qint64>(caret + sign * qint64(value));
    // HX-26: with a base address, a number is an address.
    if (value < base || value - base > quint64(std::numeric_limits<qint64>::max())) return std::nullopt;
    return qint64(value - base);
}

void HexEditor::goTo() {
    if (settingBase_) {
        const std::optional<qint64> base = parseOffset(goToField_->text().isEmpty() ? QStringLiteral("0") : goToField_->text(), 0);
        if (!base || goToField_->text().trimmed().startsWith(u'+') || goToField_->text().trimmed().startsWith(u'-')) {
            message_->setText(tr("Not an address."));
            message_->show();
            return;
        }
        closeBar();
        view_->setBaseAddress(quint64(*base));
        return;
    }
    const std::optional<qint64> offset = parseOffset(goToField_->text(), view_->caret(), view_->baseAddress());
    if (!offset || *offset < 0 || *offset > view_->buffer().size()) {
        message_->setText(view_->baseAddress() ? tr("Not an address in this file.") : tr("Not an offset of this file."));
        message_->show();
        return;
    }
    closeBar();
    view_->jumpTo(*offset);
}

bool HexEditor::followPointer(int width) {
    const std::optional<quint64> value = view_->pointerAt(view_->caret(), width, inspector_->bigEndian());
    if (!value) {
        say(tr("There are not %n bytes at the caret.", nullptr, width));
        return false;
    }
    const quint64 base = view_->baseAddress();
    if (*value < base || *value - base > quint64(view_->buffer().size())) {
        say(tr("0x%1 is not in this file.").arg(QString::number(*value, 16).toUpper()));
        return false;
    }
    view_->jumpTo(qint64(*value - base));
    return true;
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
    if (event->type() == QEvent::KeyPress && watched == bookmarkNote_) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            closeBar();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            if (addBookmark(bookmarkNote_->text(), bookmarkColour_->currentData().toInt())) closeBar();
            return true;
        }
    }
    // HX-17: Delete (or Backspace) removes the bookmark chosen in the list.
    if (event->type() == QEvent::KeyPress && watched == bookmarkList_) {  // while a note is edited, its field has the keys
        auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace) && bookmarkList_->currentItem()) {
            view_->removeBookmark(bookmarkList_->indexOfTopLevelItem(bookmarkList_->currentItem()));
            return true;
        }
    }
    if (event->type() == QEvent::KeyPress && watched == replaceField_) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            closeBar();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            replaceNext();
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
    side_->setVisible(visible);
    if (visible) inspector_->refresh();
}

bool HexEditor::isInspectorVisible() const {
    return !side_->isHidden();
}

// --- HX-14 ---------------------------------------------------------------------------------

QString HexEditor::offsetLabel(const QString& offset) const {
    return view_->display().decimalOffsets ? offset : QStringLiteral("0x") + offset;
}

void HexEditor::relabelOffsets() {
    listBookmarks();
    for (QTreeWidget* list : {results_, stringList_})
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = list->topLevelItem(i);
            item->setText(0, offsetLabel(view_->offsetText(item->data(0, Qt::UserRole).toLongLong())));
        }
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
        if (const auto* field = reinterpret_cast<const plumacode::templates::Field*>(item->data(0, Qt::UserRole).value<quintptr>()))
            item->setText(2, offsetLabel(view_->offsetText(field->offset)));
        for (int i = 0; i < item->childCount(); ++i) walk(item->child(i));
    };
    for (int i = 0; i < structureTree_->topLevelItemCount(); ++i) walk(structureTree_->topLevelItem(i));
}

void HexEditor::say(const QString& text) {
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
}

bool HexEditor::needsAll(std::function<void()> retry) {
    // HX-21: a file on a server read as shown: all of it first, then this again.
    if (view_->buffer().isComplete()) return false;
    view_->whenComplete(std::move(retry));
    return true;
}

std::optional<std::pair<qint64, qint64>> HexEditor::selectedRange() {
    if (!view_->buffer().isComplete()) {
        view_->whenComplete({});
        say(tr("Reading the whole file from the server first; try again when it is here."));
        return std::nullopt;
    }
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
    bookmarkBar_->hide();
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
    if (needsAll([this, count, pattern] { insertBytes(count, pattern); })) return false;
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
    if (needsAll([this, format] { copyAs(format); })) return false;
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
    if (needsAll([this] { showChecksums(); })) return;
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
    const QString size = QLocale().toString(end - start);
    const QString what = selected ? tr("The selection, from 0x%1 to 0x%2. Bytes: %3")
                                        .arg(QString::number(start, 16).toUpper(), QString::number(end - 1, 16).toUpper(), size)
                                  : tr("The whole document. Bytes: %1").arg(size);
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

// --- HX-17 ---------------------------------------------------------------------------------

void HexEditor::openBookmarkBar() {
    findBar_->hide();
    goToBar_->hide();
    bytesBar_->hide();
    message_->hide();
    bookmarkNote_->clear();
    bookmarkBar_->show();
    bookmarkNote_->setFocus();
}

bool HexEditor::addBookmark(const QString& note, int colour) {
    const auto [start, end] = view_->selection();
    qint64 from = start;
    qint64 length = end - start;
    if (length <= 0) {
        if (view_->caret() >= view_->buffer().size()) {
            say(tr("Select the bytes first."));
            return false;
        }
        from = view_->caret();
        length = 1;
    }
    view_->addBookmark({from, length, colour, note.trimmed()});
    return true;
}

void HexEditor::listBookmarks() {
    listingBookmarks_ = true;
    const int current = bookmarkList_->currentIndex().row();
    bookmarkList_->clear();
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const plumacode::hextools::Bookmark& b : view_->bookmarks()) {
        const QString offset = view_->offsetText(b.start);
        auto* item = new QTreeWidgetItem(bookmarkList_, {offsetLabel(offset),
                                                         QLocale().toString(b.length), b.note});
        QPixmap swatch(10, 10);
        swatch.fill(QColor::fromRgb(QRgb(plumacode::hextools::bookmarkColour(b.colour))));
        item->setIcon(0, QIcon(swatch));
        item->setFont(0, mono);
        item->setData(0, Qt::UserRole, b.start);
        item->setData(1, Qt::UserRole, b.length);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    if (current >= 0 && current < bookmarkList_->topLevelItemCount()) bookmarkList_->setCurrentItem(bookmarkList_->topLevelItem(current));
    listingBookmarks_ = false;
    side_->setTabText(1, view_->bookmarks().isEmpty() ? tr("Bookmarks") : tr("Bookmarks (%1)").arg(view_->bookmarks().size()));
}

// --- HX-20 ---------------------------------------------------------------------------------

void HexEditor::setMinimapVisible(bool visible) {
    minimap_->setVisible(visible);
    if (visible) minimap_->refresh();
}

void HexEditor::showStatistics() {
    if (needsAll([this] { showStatistics(); })) return;
    const auto [selStart, selEnd] = view_->selection();
    const bool selected = selEnd > selStart;
    const qint64 start = selected ? selStart : 0;
    const qint64 end = selected ? selEnd : view_->buffer().size();
    std::optional<hextools::Histogram> h;
    const qint64 total = end - start;
    if (total < (32 << 20)) {
        h = hextools::histogram(view_->buffer(), start, end);
    } else {
        QProgressDialog progress(tr("Counting the bytes…"), tr("Cancel"), 0, 1000, this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(300);
        h = hextools::histogram(view_->buffer(), start, end, [&](qint64 done) {
            progress.setValue(int(done * 1000 / total));
            QApplication::processEvents();
            return !progress.wasCanceled();
        });
    }
    if (!h) return;
    if (statisticsDialog_) statisticsDialog_->close();

    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("hexStatistics"));
    dialog->setWindowTitle(tr("Byte Statistics"));
    auto* layout = new QVBoxLayout(dialog);
    const QString size = QLocale().toString(total);
    layout->addWidget(new QLabel(selected ? tr("The selection, from 0x%1 to 0x%2. Bytes: %3")
                                                .arg(QString::number(start, 16).toUpper(), QString::number(end - 1, 16).toUpper(), size)
                                          : tr("The whole document. Bytes: %1").arg(size),
                                 dialog));
    const double bits = hextools::entropy(*h);
    QString kind;
    if (total == 0) kind = QString();
    else if (bits > 7.5) kind = tr("as compressed or encrypted data");
    else if (bits < 1.0) kind = tr("mostly the same byte");
    auto* entropy = new QLabel(tr("Entropy: %1 bits per byte%2").arg(QLocale().toString(bits, 'f', 3), kind.isEmpty() ? QString() : QStringLiteral(", ") + kind), dialog);
    entropy->setObjectName(QStringLiteral("hexEntropy"));
    layout->addWidget(entropy);
    qint64 printable = 0;
    for (int i = 0x20; i < 0x7F; ++i) printable += (*h)[size_t(i)];
    printable += (*h)[size_t('\t')] + (*h)[size_t('\n')] + (*h)[size_t('\r')];
    int common = 0;
    for (int i = 1; i < 256; ++i)
        if ((*h)[size_t(i)] > (*h)[size_t(common)]) common = i;
    auto percent = [total](qint64 n) { return total ? QLocale().toString(100.0 * double(n) / double(total), 'f', 1) : QStringLiteral("0"); };
    auto* counts = new QLabel(tr("Zero bytes: %1%. Text (printable ASCII): %2%. The most frequent: %3, %4%.")
                                  .arg(percent((*h)[0]), percent(printable),
                                       QStringLiteral("%1").arg(common, 2, 16, QLatin1Char('0')).toUpper(), percent((*h)[size_t(common)])),
                              dialog);
    counts->setWordWrap(true);
    layout->addWidget(counts);
    auto* chart = new HistogramChart(*h, dialog);
    chart->setObjectName(QStringLiteral("hexHistogram"));
    layout->addWidget(chart, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(buttons);
    statisticsDialog_ = dialog;
    dialog->show();
}

void HexEditor::showDisassembly() {
    setInspectorVisible(true);
    side_->setCurrentWidget(disassembly_);
    const auto [s, e] = view_->selection();
    // At the start of an executable, from its entry point.
    if (e <= s && view_->caret() == 0 && disassembly_->fromEntryPoint()) return;
    disassembly_->disassembleFrom(e > s ? s : view_->caret());
}

void HexEditor::showPicture() {
    setInspectorVisible(true);
    side_->setCurrentWidget(picture_);
    const auto [s, e] = view_->selection();
    picture_->setStart(e > s ? s : 0);
}

void HexEditor::showStrings() {
    setInspectorVisible(true);
    side_->setCurrentWidget(stringsTab_);
    extractStrings();
    stringList_->setFocus();
}

int HexEditor::extractStrings() {
    if (needsAll([this] { extractStrings(); })) return 0;
    const auto [selStart, selEnd] = view_->selection();
    const bool selected = selEnd > selStart;
    const qint64 start = selected ? selStart : 0;
    const qint64 end = selected ? selEnd : view_->buffer().size();
    const qint64 total = end - start;
    constexpr qint64 kLimit = 100000;
    std::optional<std::vector<hextools::FoundString>> found;
    if (total < (32 << 20)) {
        found = hextools::findStrings(view_->buffer(), start, end, stringMinimum_->value(), stringUtf16_->isChecked(), kLimit + 1);
    } else {
        QProgressDialog progress(tr("Looking for strings…"), tr("Cancel"), 0, 1000, this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(300);
        found = hextools::findStrings(view_->buffer(), start, end, stringMinimum_->value(), stringUtf16_->isChecked(), kLimit + 1,
                                      [&](qint64 done) {
                                          progress.setValue(int(done * 1000 / total));
                                          QApplication::processEvents();
                                          return !progress.wasCanceled();
                                      });
    }
    stringList_->clear();
    if (!found) {
        stringMessage_->setText(tr("Cancelled."));
        return 0;
    }
    const qint64 shown = std::min<qint64>(qint64(found->size()), kLimit);
    QList<QTreeWidgetItem*> items;
    items.reserve(shown);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (qint64 i = 0; i < shown; ++i) {
        const hextools::FoundString& f = (*found)[size_t(i)];
        const QString offset = view_->offsetText(f.offset);
        QString text = f.text;
        if (f.length / (f.utf16 ? 2 : 1) > text.size()) text += QStringLiteral("…");
        auto* item = new QTreeWidgetItem({offsetLabel(offset), text});
        item->setData(0, Qt::UserRole, f.offset);
        item->setData(1, Qt::UserRole, f.length);
        item->setFont(0, mono);
        item->setToolTip(1, text);
        items.append(item);
    }
    stringList_->addTopLevelItems(items);
    const QString where = selected ? tr("in the selection") : tr("in the document");
    stringMessage_->setText(qint64(found->size()) > kLimit ? tr("The first %1 strings %2.").arg(QLocale().toString(kLimit), where)
                                                           : tr("Strings %1: %2.").arg(where, QLocale().toString(qint64(found->size()))));
    return int(shown);
}

// --- HX-16 ---------------------------------------------------------------------------------

namespace {
// The parts' colours, in turn.
const quint32 kPartColours[] = {0x61AFEF, 0x98C379, 0xE5C07B, 0xC678DD, 0x56B6C2, 0xD19A66, 0xE06C75, 0xABB2BF};
}  // namespace

QTreeWidgetItem* HexEditor::structureItem(const plumacode::templates::Field& field) const {
    const QString offset = view_->offsetText(field.offset);
    auto* item = new QTreeWidgetItem({field.name, field.value, offsetLabel(offset),
                                      QLocale().toString(field.length)});
    item->setData(0, Qt::UserRole, quintptr(&field));
    item->setToolTip(1, field.value);
    if (field.problem) {
        for (int c = 0; c < 4; ++c) item->setForeground(c, QColor(0xE0, 0x40, 0x40));
        item->setToolTip(0, tr("Something is wrong here, or the file ends"));
    }
    if (!field.children.empty()) item->addChild(new QTreeWidgetItem({QStringLiteral("…")}));  // made when expanded
    return item;
}

QStringList HexEditor::templateFolders() const {
    return window() ? window()->property(kTemplateFoldersProperty).toStringList() : QStringList();
}

void HexEditor::refreshTemplates() {
    // The .hexstruct files of the folders, and those chosen by hand; by name.
    QStringList paths = extraTemplates_;
    for (const QString& folder : templateFolders()) {
        const QFileInfoList files = QDir(folder).entryInfoList({QStringLiteral("*.hexstruct")}, QDir::Files, QDir::Name);
        for (const QFileInfo& f : files)
            if (!paths.contains(f.absoluteFilePath())) paths << f.absoluteFilePath();
    }
    const QString chosen = structureFormat_->currentData().toInt() >= kUserTemplate ? templatePaths_.value(structureFormat_->currentData().toInt() - kUserTemplate)
                                                                                   : QString();
    const int chosenBuiltin = structureFormat_->currentData().toInt();
    const QSignalBlocker block(structureFormat_);
    while (structureFormat_->count() > 1 + int(plumacode::templates::allFormats().size())) structureFormat_->removeItem(structureFormat_->count() - 1);
    templatePaths_ = paths;
    if (!paths.isEmpty()) structureFormat_->insertSeparator(structureFormat_->count());
    for (int i = 0; i < paths.size(); ++i) {
        QFile file(paths[i]);
        QString name = QFileInfo(paths[i]).completeBaseName();
        if (file.open(QIODevice::ReadOnly))
            if (const auto t = plumacode::hexpat::Template::compile(QString::fromUtf8(file.read(1 << 20))); t && !t->name().isEmpty()) name = t->name();
        structureFormat_->addItem(name, kUserTemplate + i);
        structureFormat_->setItemData(structureFormat_->count() - 1, paths[i], Qt::ToolTipRole);
    }
    const int index = structureFormat_->findData(chosen.isEmpty() ? chosenBuiltin : kUserTemplate + int(paths.indexOf(chosen)));
    structureFormat_->setCurrentIndex(std::max(0, index));
}

bool HexEditor::useTemplate(const QString& path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (!extraTemplates_.contains(absolute)) extraTemplates_ << absolute;
    refreshTemplates();
    {
        const QSignalBlocker block(structureFormat_);
        structureFormat_->setCurrentIndex(structureFormat_->findData(kUserTemplate + int(templatePaths_.indexOf(absolute))));
    }
    setInspectorVisible(true);
    side_->setCurrentWidget(structureTab_);
    readStructure();
    return structureMessage_->text().isEmpty();
}

int HexEditor::readStructure() {
    structureTimer_->stop();
    const int chosen = structureFormat_->currentData().toInt();
    std::optional<plumacode::templates::Format> format;
    QString templatePath;
    if (chosen >= kUserTemplate) templatePath = templatePaths_.value(chosen - kUserTemplate);
    else if (chosen >= 0) format = plumacode::templates::Format(chosen);
    else format = plumacode::templates::detect(view_->buffer());
    structureTree_->clear();
    structure_.clear();
    structureRead_ = true;
    QString message;
    auto compileTemplate = [&](const QString& path, plumacode::hexpat::Error* error) -> std::optional<plumacode::hexpat::Template> {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error) *error = {0, file.errorString()};
            return std::nullopt;
        }
        return plumacode::hexpat::Template::compile(QString::fromUtf8(file.read(1 << 20)), error);
    };
    // HX-23: no built-in format: a template of one's own whose #pragma magic matches.
    if (chosen < 0 && !format)
        for (const QString& path : std::as_const(templatePaths_))
            if (const auto t = compileTemplate(path, nullptr); t && t->matches(view_->buffer())) {
                templatePath = path;
                break;
            }
    if (!templatePath.isEmpty()) {
        plumacode::hexpat::Error error;
        if (const auto t = compileTemplate(templatePath, &error)) {
            structure_ = t->run(view_->buffer(), &error);
            if (!error.message.isEmpty())
                message = tr("%1, line %2: %3").arg(QFileInfo(templatePath).fileName()).arg(error.line).arg(error.message);
        } else {
            message = error.line > 0 ? tr("%1, line %2: %3").arg(QFileInfo(templatePath).fileName()).arg(error.line).arg(error.message)
                                     : tr("%1: %2").arg(QFileInfo(templatePath).fileName(), error.message);
        }
    } else if (format) {
        structure_ = plumacode::templates::parse(view_->buffer(), *format);
    }
    QList<QTreeWidgetItem*> items;
    for (size_t i = 0; i < structure_.size(); ++i) {
        QTreeWidgetItem* item = structureItem(structure_[i]);
        QPixmap swatch(10, 10);
        swatch.fill(QColor::fromRgb(QRgb(kPartColours[i % std::size(kPartColours)])));
        item->setIcon(0, QIcon(swatch));
        items.append(item);
    }
    structureTree_->addTopLevelItems(items);
    if (!message.isEmpty()) structureMessage_->setText(message);
    else if (!format && templatePath.isEmpty())
        structureMessage_->setText(tr("Not a format PlumaCode knows (Format lists them), nor one of your templates (Template…)."));
    else if (structure_.empty() && format) structureMessage_->setText(tr("The bytes are not %1.").arg(plumacode::templates::formatName(*format)));
    else structureMessage_->setText(QString());
    colourStructure();
    return int(structure_.size());
}

void HexEditor::colourStructure() {
    QList<HexView::Region> regions;
    if (structureColours_->isChecked())
        for (size_t i = 0; i < structure_.size(); ++i)
            regions.append({structure_[i].offset, structure_[i].length, kPartColours[i % std::size(kPartColours)]});
    view_->setRegions(regions);
}

void HexEditor::showStructure() {
    setInspectorVisible(true);
    side_->setCurrentWidget(structureTab_);
    refreshTemplates();
    if (needsAll([this] { showStructure(); })) return;
    if (!structureRead_) readStructure();
    structureTree_->setFocus();
}
