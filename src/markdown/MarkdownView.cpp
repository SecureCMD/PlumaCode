// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MarkdownView.h"

#include <algorithm>
#include <cmath>
#include <atomic>

#include "markdown/MdOutline.h"

#include <QApplication>
#include <QStyleHints>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QUrl>
#include <QtMath>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QMimeData>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QThreadPool>
#include <QActionGroup>
#include <QClipboard>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>
#include <QToolTip>

#include "markdown/MdLayout.h"
#include "markdown/MdLines.h"

namespace plumamd {

namespace {
std::atomic<int> createdViews{0};
std::atomic<bool> preparedFonts{false};

// The pool that warms the fonts. QGuiApplication tears the font database down before
// QCoreApplication waits for the global pool, so a warm-up still running when the program quits
// would use it after it is gone: the program waits for it on aboutToQuit instead.
QThreadPool& fontPool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool(qApp);
        p->setMaxThreadCount(1);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, p, [p] { p->waitForDone(); });
        return p;
    }();
    return *pool;
}
}  // namespace

int MarkdownView::instancesCreated() {
    return createdViews.load();
}

bool MarkdownView::fontsPrepared() {
    return preparedFonts.load();
}

MarkdownView::MarkdownView(QWidget* parent) : QTextEdit(parent) {
    ++createdViews;
    setAcceptRichText(false);
    setLineWrapMode(QTextEdit::NoWrap);  // wrapping is done by MdLayout
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    layout_ = new MdLayout(document());
    document()->setDocumentLayout(layout_);
    // MD-18: light or dark, at the top right.
    appearanceButton_ = new QToolButton(viewport());
    appearanceButton_->setObjectName(QStringLiteral("appearanceButton"));
    appearanceButton_->setFocusPolicy(Qt::NoFocus);
    appearanceButton_->setCursor(Qt::ArrowCursor);
    appearanceButton_->setFixedSize(30, 30);
    appearanceButton_->setIconSize(QSize(18, 18));
    connect(appearanceButton_, &QToolButton::clicked, this, &MarkdownView::appearanceToggleRequested);
    applyTheme(plumacode::Theme::builtin(systemIsDark()));

    connect(this, &QTextEdit::cursorPositionChanged, this, &MarkdownView::updateActiveRange);
    connect(this, &QTextEdit::selectionChanged, this, &MarkdownView::updateActiveRange);
    // TB-10: whole rows or columns stay selected only until the caret or the text moves.
    connect(this, &QTextEdit::cursorPositionChanged, this, [this] {
        if (!settingCells_) endCellSelection();
    });
    connect(document(), &QTextDocument::contentsChanged, this, [this] {
        if (!settingCells_) endCellSelection();
    });
    // The options button of a table follows the mouse; scrolling or editing hides it.
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { showTableButton(-1); });
    connect(this, &QTextEdit::textChanged, this, [this] { showTableButton(-1); });
    // U-03: follow the system's light/dark setting until a theme is chosen explicitly.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (followSystemTheme_) applyTheme(plumacode::Theme::builtin(systemIsDark()));
    });
}

bool MarkdownView::systemIsDark() {
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

void MarkdownView::setTheme(const plumacode::Theme& theme) {
    followSystemTheme_ = false;
    applyTheme(theme);
}

void MarkdownView::followSystemTheme() {
    followSystemTheme_ = true;
    applyTheme(plumacode::Theme::builtin(systemIsDark()));
}

void MarkdownView::applyTheme(const plumacode::Theme& theme) {
    const auto& c = theme.markdown.colors;
    QPalette p = palette();
    p.setColor(QPalette::Base, QColor::fromRgb(QRgb(c.background)));
    p.setColor(QPalette::Window, QColor::fromRgb(QRgb(c.background)));
    p.setColor(QPalette::Text, QColor::fromRgb(QRgb(c.text)));
    p.setColor(QPalette::Highlight, QColor::fromRgb(QRgb(c.selection)));
    p.setColor(QPalette::HighlightedText, QColor::fromRgb(QRgb(c.text)));
    setPalette(p);
    // Under the window's style sheet the viewport keeps a palette of its own: it gets this
    // one too, or its background stays the first theme's (MD-18).
    viewport()->setPalette(p);
    layout_->setTheme(theme);
    document()->setDefaultFont(layout_->textFont());
    updateAppearanceButton(theme);
}

void MarkdownView::setAppearanceButtonVisible(bool on) {
    appearanceButton_->setVisible(on);
    if (on) placeAppearanceButton();
}

void MarkdownView::placeAppearanceButton() {
    appearanceButton_->move(viewport()->width() - appearanceButton_->width() - 10, 10);
    appearanceButton_->raise();
}

// A sun on dark colours (to go light), a moon on light ones (to go dark), drawn in the colour
// of the Markdown markers on a round button of the page's colours.
void MarkdownView::updateAppearanceButton(const plumacode::Theme& theme) {
    const auto& c = theme.markdown.colors;
    const QColor background = QColor::fromRgb(QRgb(c.background));
    dark_ = plumacode::markdownIsDark(theme);
    const QColor ink = QColor::fromRgb(QRgb(c.text));
    const qreal dpr = devicePixelRatioF();
    QPixmap icon(QSize(18, 18) * dpr);
    icon.setDevicePixelRatio(dpr);
    icon.fill(Qt::transparent);
    QPainter p(&icon);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF centre(9, 9);
    if (dark_) {
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(centre, 3.6, 3.6);
        p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap));
        for (int k = 0; k < 8; ++k) {
            const qreal a = k * M_PI / 4;
            p.drawLine(centre + QPointF(std::cos(a), std::sin(a)) * 5.8, centre + QPointF(std::cos(a), std::sin(a)) * 8);
        }
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(centre, 7, 7);
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.drawEllipse(centre + QPointF(3.6, -3), 6, 6);
    }
    p.end();
    appearanceButton_->setIcon(QIcon(icon));
    const QString tip = dark_ ? tr("Light Preview") : tr("Dark Preview");
    appearanceButton_->setToolTip(tip);
    appearanceButton_->setAccessibleName(tip);
    const QColor hover = QColor::fromRgb(QRgb(c.codeBackground));
    appearanceButton_->setStyleSheet(
        QStringLiteral("QToolButton { background: %1; border: 1px solid %2; border-radius: 15px; padding: 0; }"
                       "QToolButton:hover { background: %3; }")
            .arg(background.name(), QColor::fromRgb(QRgb(c.tableBorder)).name(), hover.name()));
}

void MarkdownView::waitForBackgroundWork() {
    fontPool().waitForDone();
}

void MarkdownView::prepareFontsInBackground() {
    preparedFonts = true;
    // Font families and sizes as the default theme sets them up (MdLayout::setTheme).
    const plumacode::Theme::Markdown& m = plumacode::Theme::builtin(systemIsDark()).markdown;
    QFont text = QApplication::font();
    if (!m.fontFamily.isEmpty()) text.setFamilies(m.fontFamily.split(u',', Qt::SkipEmptyParts));
    text.setPointSizeF(m.fontSize);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (!m.monoFontFamily.isEmpty()) mono.setFamilies(m.monoFontFamily.split(u',', Qt::SkipEmptyParts));
    mono.setPointSizeF(m.monoFontSize);
    fontPool().start([text, mono] {
        // Text layout works on any thread; the font caches it fills are shared. Warms the
        // fallback fonts (CJK, emoji…) and the monospace faces used by code and source mode.
        auto layOut = [](const QString& s, const QFont& f) {
            QTextLayout layout(s, f);
            layout.beginLayout();
            layout.createLine();
            layout.endLayout();
        };
        // Fallback fonts are looked up per primary family: both the text and the mono font.
        const QString scripts = QStringLiteral("Aa ñ é ü — “” 日本語 中文 한국어 русский ελληνικά 🎉✅👍");
        layOut(scripts, text);
        layOut(scripts, mono);
        QString ascii;
        for (char16_t c = 0x20; c < 0x7F; ++c) ascii += QChar(c);
        for (bool bold : {false, true}) {
            for (bool italic : {false, true}) {
                QFont f = mono;
                f.setBold(bold);
                f.setItalic(italic);
                layOut(ascii, f);
                QFont t = text;
                t.setBold(bold);
                t.setItalic(italic);
                layOut(ascii, t);
            }
        }
    });
}

bool MarkdownView::openFile(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    const plumacode::DecodedText decoded = plumacode::decodeText(file.readAll());
    format_ = decoded.format;
    filePath_ = QFileInfo(path).absoluteFilePath();
    layout_->setBaseDirectory(QFileInfo(path).absolutePath());
    setPlainText(decoded.text);
    document()->setModified(false);
    moveCursor(QTextCursor::Start);
    return true;
}

void MarkdownView::setMarkdown(const QString& text, const QString& baseDirectory) {
    filePath_.clear();
    setBaseDirectory(baseDirectory);
    setPlainText(text);
    document()->setModified(false);
    moveCursor(QTextCursor::Start);
}

void MarkdownView::setBaseDirectory(const QString& directory) {
    layout_->setBaseDirectory(directory);
}

QString MarkdownView::linkAt(int position) const {
    const QTextBlock block = document()->findBlock(position);
    if (!block.isValid()) return {};
    // The paragraph around the position first (fast); the whole document only for a link that
    // needs its reference definition, which can be anywhere.
    QTextBlock first = block;
    QTextBlock last = block;
    for (int i = 0; i < 200 && first.previous().isValid() && !first.previous().text().trimmed().isEmpty(); ++i)
        first = first.previous();
    for (int i = 0; i < 200 && last.next().isValid() && !last.next().text().trimmed().isEmpty(); ++i) last = last.next();
    QString paragraph;
    for (QTextBlock b = first;; b = b.next()) {
        paragraph += b.text();
        if (b == last) break;
        paragraph += u'\n';
    }
    QString url = plumamd::linkAt(paragraph, position - first.position());
    if (url.isEmpty()) {
        const LineInfo* info = layout_->lineInfo(block.blockNumber());
        const int column = position - block.position();
        if (info && column < info->roles.size() && (info->roles[column] & RoleLink)) url = plumamd::linkAt(text(), position);
    }
    return url;
}

void MarkdownView::mouseMoveEvent(QMouseEvent* event) {
    if (cellDrag_) {
        // TB-10: dragging over more rows or columns.
        if (cells_.valid()) {
            const QPointF docPos = documentPosition(event->position());
            const QRectF grid = layout_->tableRect(cells_.first);
            const MdLayout::TableHit hit =
                layout_->tableAt(QPointF(std::clamp(docPos.x(), grid.left() + 1, grid.right() - 1),
                                         std::clamp(docPos.y(), grid.top() + 1, grid.bottom() - 1)));
            if (hit.first == cells_.first) {
                if (cellRows_) selectTableRows(hit.first, cellAnchor_, hit.row);
                else selectTableColumns(hit.first, cellAnchor_, hit.column);
            }
        }
        event->accept();
        return;
    }
    if (dragTable_ >= 0) {
        // Resizing a column: dragging its right border makes it wider or narrower.
        const qreal dx = documentPosition(event->position()).x() - dragStartX_;
        QList<qreal> widths = dragWidths_;
        const int k = dragBorder_;
        constexpr qreal minimum = 36;
        if (k < widths.size()) {
            widths[k] = std::max(minimum, widths[k] + dx);
            qreal total = 0;
            for (qreal w : widths) total += w;
            const qreal available = layout_->contentWidth();
            // Up to the width of the text the table grows; then the next column gives way.
            if (total > available && k + 1 < widths.size()) {
                const qreal take = std::min(total - available, widths[k + 1] - minimum);
                widths[k + 1] -= std::max<qreal>(0, take);
                total -= std::max<qreal>(0, take);
            }
            if (total > available) widths[k] = std::max(minimum, widths[k] - (total - available));
        }
        layout_->previewTableWidths(dragTable_, widths);
        event->accept();
        return;
    }
    // A pointing hand over links while Cmd/Ctrl is held, as a hint that clicking opens them.
    if (event->buttons() == Qt::NoButton) {
        const QPointF docPos = documentPosition(event->position());
        const MdLayout::TableHit hit = layout_->tableAt(docPos);
        if (hit.valid()) {
            hoverRow_ = hit.row;
            hoverColumn_ = hit.column;
            showTableButton(hit.first);
        } else if (buttonTable_ >= 0 && !layout_->tableRect(buttonTable_).adjusted(0, -30, 48, 12).contains(docPos)) {
            showTableButton(-1);
        }
        if (hit.border >= 0 && !isReadOnly()) {
            viewport()->setCursor(Qt::SplitHCursor);
            QTextEdit::mouseMoveEvent(event);
            return;
        }
        if (hit.rowEdge || hit.columnEdge) {  // TB-10: rows or columns to select
            viewport()->setCursor(Qt::ArrowCursor);
            QTextEdit::mouseMoveEvent(event);
            return;
        }
        const bool overLink = (event->modifiers() & Qt::ControlModifier) &&
                              !linkAt(cursorForPosition(event->position().toPoint()).position()).isEmpty();
        viewport()->setCursor(overLink ? Qt::PointingHandCursor : Qt::IBeamCursor);
    }
    QTextEdit::mouseMoveEvent(event);
}

bool MarkdownView::saveFile(const QString& path, QString* error) {
    const std::optional<QByteArray> bytes = plumacode::encodeText(text(), format_);
    if (!bytes) {
        if (error)
            *error = tr("The text cannot be saved as %1.").arg(QLatin1StringView(plumacode::encodingName(format_.encoding)));
        return false;
    }
    QSaveFile file(path);  // atomic: the old file stays intact if writing fails
    if (!file.open(QIODevice::WriteOnly) || file.write(*bytes) != bytes->size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    document()->setModified(false);
    if (filePath_.isEmpty()) {
        filePath_ = QFileInfo(path).absoluteFilePath();
        layout_->setBaseDirectory(QFileInfo(path).absolutePath());
    }
    return true;
}

QString MarkdownView::text() const {
    // toRawText() keeps every character; blocks are separated by U+2029.
    QString raw = document()->toRawText();
    raw.replace(QChar::ParagraphSeparator, u'\n');
    return raw;
}

// MD-02: the text at the top of the view stays at the top (the two modes have different
// heights, so the scroll value itself cannot stay), and a caret on screen stays on screen.
void MarkdownView::setSourceMode(bool on) {
    if (on == layout_->sourceMode()) return;
    const QPointF scroll(horizontalScrollBar()->value(), verticalScrollBar()->value());
    const QTextBlock top = cursorForPosition(QPoint(0, 0)).block();
    // The part of the top block above the view, as a fraction: its height changes too.
    const QRectF before = layout_->blockBoundingRect(top);
    const qreal hidden = before.height() > 0 ? (scroll.y() - before.top()) / before.height() : 0;
    const QRect caret = cursorRect();
    const bool caretShown = viewport()->rect().intersects(caret);
    layout_->setSourceMode(on);
    const QRectF after = layout_->blockBoundingRect(top);
    verticalScrollBar()->setValue(qFloor(after.top() + std::clamp<qreal>(hidden, 0, 0.99) * after.height()));
    if (caretShown) ensureCursorVisible();
}

bool MarkdownView::sourceMode() const {
    return layout_->sourceMode();
}

void MarkdownView::updateActiveRange() {
    const QTextCursor cursor = textCursor();
    const QTextBlock first = document()->findBlock(cursor.selectionStart());
    const QTextBlock last = document()->findBlock(cursor.selectionEnd());
    layout_->setActiveRange(first.position(), last.position() + last.length() - 1, cursor.position(),
                            cursor.selectionStart(), cursor.selectionEnd());
}

void MarkdownView::resizeEvent(QResizeEvent* event) {
    QTextEdit::resizeEvent(event);
    layout_->setViewportWidth(viewport()->width());
    placeAppearanceButton();
}

void MarkdownView::changeEvent(QEvent* event) {
    QTextEdit::changeEvent(event);
}

void MarkdownView::setTablesWrapByDefault(bool on) { layout_->setTablesWrapByDefault(on); }

void MarkdownView::loadRemoteImages() { layout_->setRemoteImagesAllowed(true); }

void MarkdownView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && (event->modifiers() & Qt::ControlModifier)) {
        const QString url = linkAt(cursorForPosition(event->position().toPoint()).position());
        if (!url.isEmpty()) {
            emit linkActivated(url);
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::LeftButton) {
        const QPointF docPos = documentPosition(event->position());
        if (!isReadOnly()) {
            // Dragging a column border resizes the column.
            const MdLayout::TableHit hit = layout_->tableAt(docPos);
            // TB-10: at the left of a row or the top of a column, whole rows or columns.
            if (hit.border < 0 && (hit.rowEdge || hit.columnEdge)) {
                const bool rows = hit.rowEdge;
                const int at = rows ? hit.row : hit.column;
                const bool extend = (event->modifiers() & Qt::ShiftModifier) && cells_.valid() && cells_.first == hit.first &&
                                    cellRows_ == rows;
                const int anchor = extend ? cellAnchor_ : at;
                if (rows) selectTableRows(hit.first, anchor, at);
                else selectTableColumns(hit.first, anchor, at);
                cellAnchor_ = anchor;
                cellDrag_ = true;
                setFocus(Qt::MouseFocusReason);
                event->accept();
                return;
            }
            if (hit.border >= 0) {
                dragTable_ = hit.first;
                dragBorder_ = hit.border;
                dragStartX_ = docPos.x();
                dragWidths_ = layout_->tableColumnWidths(hit.first);
                event->accept();
                return;
            }
        }
        if (layout_->remoteImageAt(docPos)) {
            // MD-07: in this document, or always.
            auto* menu = new QMenu(this);
            menu->setObjectName(QStringLiteral("remoteImagesMenu"));
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(tr("Load Remote Images in This Document"), this, &MarkdownView::loadRemoteImages);
            menu->addAction(tr("Always Load Remote Images"), this, [this] {
                loadRemoteImages();
                emit remoteImagesAlwaysRequested();
            });
            menu->popup(event->globalPosition().toPoint());
            event->accept();
            return;
        }
        if (layout_->frontMatterHeaderAt(docPos)) {
            layout_->toggleFrontMatter();
            event->accept();
            return;
        }
        const int block = layout_->taskBlockAt(docPos);
        if (block >= 0) {
            toggleTask(block);
            event->accept();
            return;
        }
    }
    QTextEdit::mousePressEvent(event);
}

void MarkdownView::toggleTask(int blockNumber) {
    const LineInfo* info = layout_->lineInfo(blockNumber);
    if (info == nullptr || info->taskBoxStart < 0) return;
    const QTextBlock block = document()->findBlockByNumber(blockNumber);
    // Replace exactly the character inside "[ ]": a normal, undoable edit of one byte.
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + info->taskBoxStart + 1);
    cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    cursor.insertText(info->taskChecked ? QStringLiteral(" ") : QStringLiteral("x"));
}

namespace {

bool isImageFile(const QString& path) {
    const QByteArray suffix = QFileInfo(path).suffix().toLower().toLatin1();
    return suffix == "svg" || QImageReader::supportedImageFormats().contains(suffix);
}

// Link destination for a path relative to the document: percent-encoded so that spaces and
// parentheses cannot end the link.
QString linkFor(const QString& relative) {
    return QString::fromLatin1(QUrl::toPercentEncoding(relative, "/-._~"));
}

}  // namespace

bool MarkdownView::canInsertFromMimeData(const QMimeData* source) const {
    return source->hasImage() || source->hasUrls() || QTextEdit::canInsertFromMimeData(source);
}

void MarkdownView::insertFromMimeData(const QMimeData* source) {
    // Image files copied in the file manager: copy them next to the document.
    if (source->hasUrls()) {
        QStringList links;
        bool allImages = true;
        for (const QUrl& url : source->urls()) {
            if (!url.isLocalFile() || !isImageFile(url.toLocalFile())) {
                allImages = false;
                break;
            }
        }
        if (allImages && !source->urls().isEmpty()) {
            for (const QUrl& url : source->urls()) {
                const QString link = copyAttachment(url.toLocalFile());
                if (!link.isEmpty())
                    links.append(QStringLiteral("![%1](%2)").arg(QFileInfo(url.toLocalFile()).completeBaseName(), link));
            }
            if (!links.isEmpty()) textCursor().insertText(links.join(u'\n'));
            return;
        }
    }
    // A bitmap (screenshot, image copied from another application).
    if (source->hasImage() && !source->hasText()) {
        const QString link = storeAttachment(qvariant_cast<QImage>(source->imageData()));
        if (!link.isEmpty()) textCursor().insertText(QStringLiteral("![](%1)").arg(link));
        return;
    }
    // Markdown is plain text: never insert rich text. In a table cell, it stays in the cell.
    if (source->hasText()) {
        const QTextCursor c = textCursor();
        const MdLayout::Cell cell = layout_->tableCellAt(c.position());
        if (!layout_->sourceMode() && cell.valid() && layout_->tableShowsGrid(c.blockNumber()) &&
            layout_->tableFirst(document()->findBlock(c.anchor()).blockNumber()) == cell.first) {
            insertIntoCell(source->text());
        } else {
            insertPlainText(source->text());
        }
    }
}

// Absolute path for `fileName` in the attachments folder, not taken yet ("" without a document).
QString MarkdownView::attachmentPath(const QString& fileName) const {
    if (filePath_.isEmpty()) return {};
    QDir dir(QFileInfo(filePath_).absoluteDir().filePath(attachmentsFolder_));
    if (!dir.mkpath(QStringLiteral("."))) return {};
    const QFileInfo info(fileName);
    QString candidate = dir.filePath(fileName);
    for (int n = 2; QFileInfo::exists(candidate); ++n)
        candidate = dir.filePath(QStringLiteral("%1-%2.%3").arg(info.completeBaseName()).arg(n).arg(info.suffix()));
    return candidate;
}

QString MarkdownView::storeAttachment(const QImage& image) {
    if (image.isNull()) return {};
    const QString name =
        QStringLiteral("pasted-image-%1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    const QString path = attachmentPath(name);
    if (path.isEmpty() || !image.save(path, "PNG")) return {};
    return linkFor(QDir(QFileInfo(filePath_).absolutePath()).relativeFilePath(path));
}

QString MarkdownView::copyAttachment(const QString& file) {
    const QString documentDir = QFileInfo(filePath_).absolutePath();
    if (filePath_.isEmpty()) return {};
    // A file that already is in the document's folder tree is linked where it is.
    const QString relative = QDir(documentDir).relativeFilePath(file);
    if (!relative.startsWith(QLatin1String(".."))) return linkFor(relative);
    const QString path = attachmentPath(QFileInfo(file).fileName());
    if (path.isEmpty() || !QFile::copy(file, path)) return {};
    return linkFor(QDir(documentDir).relativeFilePath(path));
}

// ---------------------------------------------------------------------------------------------
// Markdown editing (phase 1, block 6)

namespace {

int leadingSpaces(const QString& text, int from) {
    int i = from;
    while (i < text.size() && text[i] == u' ') ++i;
    return i - from;
}

bool isBlank(QStringView text) {
    for (QChar c : text)
        if (!c.isSpace()) return false;
    return true;
}

}  // namespace

namespace {

// A list item line as the user sees it in the text (editing works on what is written, like
// other editors, rather than on CommonMark's stricter reading: "- " under a paragraph line is
// an empty item to the user, not paragraph text).
struct ItemLine {
    bool valid = false;
    QString lead;     // indentation and quote markers before the marker
    QString marker;   // "-", "*", "+", "3." or "3)"
    QString gap;      // spaces after the marker
    bool task = false;
    int contentStart = 0;  // after the marker, the gap and the checkbox
    bool ordered() const { return !marker.isEmpty() && marker[0].isDigit(); }
    int indentUnit() const { return int(marker.size() + std::max<qsizetype>(1, gap.size())); }
};

ItemLine itemLine(const QString& text) {
    static const QRegularExpression re(
        QStringLiteral("^((?:[ \\t]*>[ ]?)*[ \\t]*)([-+*]|\\d{1,9}[.)])([ \\t]+|$)(\\[[ xX]\\](?:[ \\t]|$))?"));
    const QRegularExpressionMatch m = re.match(text);
    ItemLine item;
    if (!m.hasMatch()) return item;
    item.valid = true;
    item.lead = m.captured(1);
    item.marker = m.captured(2);
    item.gap = m.captured(3);
    item.task = m.capturedLength(4) > 0;
    item.contentStart = int(m.capturedEnd(0));
    return item;
}

// Quote markers and indentation at the start of a line ("> > ", "  ").
QString linePrefix(const QString& text) {
    static const QRegularExpression re(QStringLiteral("^(?:[ \\t]*>[ ]?)*[ \\t]*"));
    return re.match(text).captured(0);
}

}  // namespace

void MarkdownView::keyPressEvent(QKeyEvent* event) {
    // Never interfere with an input method composition (e.g. Enter confirming a candidate).
    const bool composing = !textCursor().block().layout()->preeditAreaText().isEmpty();
    // TB-10: keys on whole rows or columns.
    if (cells_.valid() && !composing) {
        if (event->matches(QKeySequence::Copy)) {
            copyText();
            return;
        }
        if (event->matches(QKeySequence::Cut)) {
            cutText();
            return;
        }
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && !isReadOnly()) {
            emptySelectedCells();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            endCellSelection();
            return;
        }
        const Qt::Key key = Qt::Key(event->key());
        if (key != Qt::Key_Shift && key != Qt::Key_Control && key != Qt::Key_Meta && key != Qt::Key_Alt) endCellSelection();
    }
    if (!composing && !isReadOnly() && tableKey(event)) return;
    // MA-02: "=?" gives way to the result.
    if (!composing && !isReadOnly() && event->text() == QLatin1String("?") && writeMathResult()) return;
    if (!composing && !isReadOnly()) {
        if (event->matches(QKeySequence::Bold)) {
            toggleBold();
            return;
        }
        if (event->matches(QKeySequence::Italic)) {
            toggleItalic();
            return;
        }
        const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
            (mods == Qt::NoModifier || mods == Qt::ShiftModifier)) {
            writeMathResult();  // MA-02: "=" and Enter write the result before the new line
            newLine(mods == Qt::NoModifier);
            return;
        }
        if (event->key() == Qt::Key_Backtab || (event->key() == Qt::Key_Tab && mods == Qt::ShiftModifier)) {
            indentLines(false);
            return;
        }
        if (event->key() == Qt::Key_Tab && mods == Qt::NoModifier) {
            const QTextCursor c = textCursor();
            const bool multiLine = document()->findBlock(c.selectionStart()) != document()->findBlock(c.selectionEnd());
            if (multiLine || itemLine(c.block().text()).valid) {
                indentLines(true);
                return;
            }
        }
    }
    QTextEdit::keyPressEvent(event);
}

bool MarkdownView::writeMathResult() {
    QTextCursor c = textCursor();
    if (!math_ || c.hasSelection() || c.positionInBlock() > 4096) return false;
    const QString line = c.block().text().left(c.positionInBlock());
    qsizetype end = line.size();
    while (end > 0 && line[end - 1].isSpace()) --end;
    if (end == 0 || line[end - 1] != u'=') return false;
    const auto result = plumacode::math::evaluateBeforeEquals(QStringView(line).left(end - 1), mathDecimal_);
    if (!result) return false;
    c.insertText(plumacode::math::format(*result, plumacode::math::Output::Decimal, mathDecimal_));
    setTextCursor(c);
    return true;
}

// Wraps the selection in `marker` (or removes it when the selection already is wrapped).
// Without a selection, inserts an empty pair with the cursor inside, or removes an empty pair.
void MarkdownView::toggleWrap(const QString& marker) {
    QTextCursor c = textCursor();
    const QString all = text();
    const int m = int(marker.size());
    c.beginEditBlock();
    if (!c.hasSelection()) {
        const int pos = c.position();
        if (pos >= m && pos + m <= all.size() && all.mid(pos - m, m) == marker && all.mid(pos, m) == marker) {
            c.setPosition(pos - m);
            c.setPosition(pos + m, QTextCursor::KeepAnchor);
            c.removeSelectedText();
        } else {
            c.insertText(marker + marker);
            c.setPosition(pos + m);
        }
        c.endEditBlock();
        setTextCursor(c);
        return;
    }

    int start = c.selectionStart();
    int end = c.selectionEnd();
    // Whitespace at the edges stays outside the markers ("**word **" is not bold).
    while (start < end && all[start].isSpace()) ++start;
    while (end > start && all[end - 1].isSpace()) --end;
    if (start == end) {
        c.endEditBlock();
        return;
    }
    // "*" and "**" share a character: count the run of marker characters on each side. A run
    // holds italic when its length is odd (1 or 3) and bold when it is 2 or more.
    const QChar mc = marker[0];
    auto runBefore = [&](int pos) {
        int n = 0;
        while (pos - n - 1 >= 0 && all[pos - n - 1] == mc) ++n;
        return n;
    };
    auto runAfter = [&](int pos) {
        int n = 0;
        while (pos + n < all.size() && all[pos + n] == mc) ++n;
        return n;
    };
    auto holds = [m](int run) { return m == 1 ? run % 2 == 1 : run >= 2; };
    auto wrappedOutside = [&] { return holds(runBefore(start)) && holds(runAfter(end)); };
    auto wrappedInside = [&] {
        if (end - start < 2 * m) return false;
        int left = 0;
        while (start + left < end && all[start + left] == mc) ++left;
        int right = 0;
        while (end - right - 1 >= start && all[end - right - 1] == mc) ++right;
        return holds(left) && holds(right) && left + right <= end - start;
    };
    QTextCursor edit(document());
    if (wrappedOutside()) {
        edit.setPosition(end);
        edit.setPosition(end + m, QTextCursor::KeepAnchor);
        edit.removeSelectedText();
        edit.setPosition(start - m);
        edit.setPosition(start, QTextCursor::KeepAnchor);
        edit.removeSelectedText();
        start -= m;
        end -= m;
    } else if (wrappedInside()) {
        edit.setPosition(end - m);
        edit.setPosition(end, QTextCursor::KeepAnchor);
        edit.removeSelectedText();
        edit.setPosition(start);
        edit.setPosition(start + m, QTextCursor::KeepAnchor);
        edit.removeSelectedText();
        end -= 2 * m;
    } else {
        // Emphasis cannot span blank lines: wrap each non-blank line of the selection.
        const QString selected = all.mid(start, end - start);
        QStringList lines = selected.split(u'\n');
        for (QString& line : lines) {
            if (isBlank(line)) continue;
            int b = 0;
            int e = int(line.size());
            while (b < e && line[b].isSpace()) ++b;
            while (e > b && line[e - 1].isSpace()) --e;
            line = line.left(b) + marker + line.mid(b, e - b) + marker + line.mid(e);
        }
        const QString wrapped = lines.join(u'\n');
        edit.setPosition(start);
        edit.setPosition(end, QTextCursor::KeepAnchor);
        edit.insertText(wrapped);
        if (lines.size() == 1) {
            const int length = end - start;
            start += m;  // keep the text selected, inside the markers
            end = start + length;
        } else {
            end = start + int(wrapped.size());
        }
    }
    c.endEditBlock();
    QTextCursor selection(document());
    selection.setPosition(start);
    selection.setPosition(end, QTextCursor::KeepAnchor);
    setTextCursor(selection);
}

// Enter. In a list item: a new item with the same marker (next number, unchecked task); on an
// empty item the list ends (or the item moves out one level). In a quote: the next line keeps
// the quote markers. In code: the next line keeps the indentation. `continueItem` is false for
// Shift+Enter, which starts a continuation line of the same item instead of a new item.
void MarkdownView::newLine(bool continueItem) {
    QTextCursor c = textCursor();
    c.beginEditBlock();
    if (c.hasSelection()) c.removeSelectedText();
    const QTextBlock block = c.block();
    const QString line = block.text();
    const int column = c.positionInBlock();
    const LineInfo* info = layout_->lineInfo(block.blockNumber());
    const bool code = info && (info->kind == LineKind::Code || info->kind == LineKind::FrontMatter ||
                               info->kind == LineKind::FenceMarker);
    const ItemLine item = code ? ItemLine{} : itemLine(line);
    QString prefix;
    bool renumber = false;

    if (item.valid && column >= item.lead.size() + item.marker.size()) {
        const bool empty = isBlank(QStringView(line).sliced(std::min<int>(item.contentStart, int(line.size()))));
        if (continueItem && empty) {
            // Empty item: a nested one moves out one level, a top-level one ends the list.
            QString indentation = item.lead.mid(int(item.lead.lastIndexOf(u'>')) + 1);
            if (item.lead.contains(u'>') && indentation.startsWith(u' ')) indentation.remove(0, 1);
            if (!indentation.isEmpty()) {
                c.endEditBlock();
                indentLines(false);
                return;
            }
            QTextCursor clear(block);
            clear.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            clear.insertText(item.lead.trimmed().isEmpty() ? QString() : item.lead);
            c.endEditBlock();
            setTextCursor(clear);
            return;
        }
        if (continueItem) {
            QString marker = item.marker;
            if (item.ordered()) {
                const QChar delimiter = marker.back();
                marker = QString::number(marker.chopped(1).toLongLong() + 1) + delimiter;
                renumber = true;
            }
            prefix = item.lead + marker + (item.gap.isEmpty() ? QStringLiteral(" ") : item.gap);
            if (item.task) prefix += QStringLiteral("[ ] ");
        } else {
            // Continuation line: aligned with the item's text, quote markers kept.
            prefix = item.lead + QString(int(item.marker.size() + std::max<qsizetype>(1, item.gap.size())), u' ');
        }
    } else if (code) {
        int i = 0;
        while (i < column && i < line.size() && (line[i] == u' ' || line[i] == u'\t')) ++i;
        prefix = line.left(i);
    } else {
        const QString lead = linePrefix(line);
        if (lead.contains(u'>') && column >= lead.size()) {
            if (continueItem && isBlank(QStringView(line).sliced(lead.size()))) {
                // "> " alone: Enter leaves the quote.
                QTextCursor clear(block);
                clear.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
                clear.removeSelectedText();
                c.endEditBlock();
                setTextCursor(clear);
                return;
            }
            prefix = lead;
        } else if (info && info->listDepth > 0 && column >= lead.size()) {
            prefix = lead;  // continuation line of a list item
        }
    }

    // A real line break: QTextEdit would insert U+2028 for Shift+Enter, which is not Markdown.
    c.insertText(QStringLiteral("\n") + prefix);
    if (renumber) renumberAfter(c.blockNumber());
    c.endEditBlock();
    setTextCursor(c);
}

// After inserting ordered item `blockNumber`, renumbers the following items of the same list
// (same indentation and delimiter) so that the numbers stay consecutive.
void MarkdownView::renumberAfter(int blockNumber) {
    const QTextBlock start = document()->findBlockByNumber(blockNumber);
    const ItemLine first = itemLine(start.text());
    if (!first.valid || !first.ordered()) return;
    const QChar delimiter = first.marker.back();
    long long number = first.marker.chopped(1).toLongLong();
    for (QTextBlock b = start.next(); b.isValid(); b = b.next()) {
        const QString text = b.text();
        if (isBlank(text)) break;
        const ItemLine item = itemLine(text);
        if (!item.valid) {
            if (linePrefix(text).size() > first.lead.size()) continue;  // continuation of an item
            break;
        }
        if (item.lead.size() > first.lead.size()) continue;  // nested item
        if (item.lead != first.lead || !item.ordered() || item.marker.back() != delimiter) break;
        ++number;
        const QString wanted = QString::number(number) + delimiter;
        if (item.marker == wanted) break;  // the rest is already consecutive
        QTextCursor fix(b);
        fix.setPosition(b.position() + int(item.lead.size()));
        fix.setPosition(b.position() + int(item.lead.size() + item.marker.size()), QTextCursor::KeepAnchor);
        fix.insertText(wanted);
    }
}

// Tab / Shift+Tab. List items move by the width of their marker and its spaces ("- " is 2,
// "10. " is 4), which is what CommonMark needs to nest an item under the previous one. Other
// lines move by 4 spaces (Shift+Tab also removes a leading tab).
void MarkdownView::indentLines(bool indent) {
    QTextCursor c = textCursor();
    QTextBlock first = document()->findBlock(c.selectionStart());
    QTextBlock last = document()->findBlock(c.selectionEnd());
    if (c.hasSelection() && last != first && c.selectionEnd() == last.position()) last = last.previous();
    // A selection that starts at the beginning of a line keeps covering whole lines.
    const bool fromLineStart = c.hasSelection() && c.selectionStart() == first.position();
    const int anchorEnd = c.selectionEnd();
    const int endBlock = document()->findBlock(anchorEnd).blockNumber();
    const int endColumnFromEnd = document()->findBlock(anchorEnd).length() - 1 - (anchorEnd - document()->findBlock(anchorEnd).position());

    // Single cursor outside a list: Tab is a tab character.
    if (indent && first == last && !c.hasSelection() && !itemLine(first.text()).valid) {
        c.insertText(QStringLiteral("\t"));
        setTextCursor(c);
        return;
    }

    QTextCursor edit(document());
    edit.beginEditBlock();
    for (QTextBlock b = first;; b = b.next()) {
        const QString text = b.text();
        const ItemLine item = itemLine(text);
        // Indentation goes after the quote markers.
        const QString lead = item.valid ? item.lead : linePrefix(text);
        int at = int(lead.lastIndexOf(u'>')) + 1;
        if (at > 0 && at < text.size() && text[at] == u' ') ++at;
        const int unit = item.valid ? item.indentUnit() : 4;
        const int existing = int(lead.size()) - at;  // spaces/tabs between quote markers and text
        if (indent) {
            if (item.valid || !isBlank(text)) {
                edit.setPosition(b.position() + at);
                edit.insertText(QString(unit, u' '));
            }
        } else if (existing > 0) {
            const int remove = text[at] == u'\t' ? 1 : std::min(unit, leadingSpaces(text, at));
            edit.setPosition(b.position() + at);
            edit.setPosition(b.position() + at + remove, QTextCursor::KeepAnchor);
            edit.removeSelectedText();
        }
        if (b == last) break;
    }
    edit.endEditBlock();

    if (fromLineStart) {
        const QTextBlock end = document()->findBlockByNumber(endBlock);
        QTextCursor selection(document());
        selection.setPosition(first.position());
        selection.setPosition(end.position() + end.length() - 1 - endColumnFromEnd, QTextCursor::KeepAnchor);
        setTextCursor(selection);
    }
}

// ---------------------------------------------------------------------------------------------
// Tables: edited in their cells, like a word processor's, while the text stays Markdown.

QPointF MarkdownView::documentPosition(const QPointF& viewportPosition) const {
    return viewportPosition + QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value());
}

void MarkdownView::setTablesAsSource(bool on) {
    layout_->setTablesAsSource(on);
}

bool MarkdownView::tablesAsSource() const {
    return layout_->tablesAsSource();
}

// Replaces the text of a line, touching only the characters that change.
void MarkdownView::replaceLine(QTextCursor& cursor, int blockNumber, const QString& text) {
    const QTextBlock block = document()->findBlockByNumber(blockNumber);
    const QString old = block.text();
    if (!block.isValid() || old == text) return;
    int head = 0;
    while (head < old.size() && head < text.size() && old.at(head) == text.at(head)) ++head;
    int tail = 0;
    while (tail < old.size() - head && tail < text.size() - head &&
           old.at(old.size() - 1 - tail) == text.at(text.size() - 1 - tail))
        ++tail;
    cursor.setPosition(block.position() + head);
    cursor.setPosition(block.position() + int(old.size()) - tail, QTextCursor::KeepAnchor);
    cursor.insertText(text.mid(head, text.size() - head - tail));
}

void MarkdownView::goToTableCell(int first, int row, int column, bool select) {
    const MdLayout::Cell cell = layout_->tableCell(first, row, column);
    if (!cell.valid()) return;
    QTextCursor c = textCursor();
    if (select && cell.end > cell.begin) {
        c.setPosition(cell.begin);
        c.setPosition(cell.end, QTextCursor::KeepAnchor);
    } else {
        c.setPosition(select ? cell.begin : cell.end);
    }
    setTextCursor(c);
    ensureCursorVisible();
}

// Up from the header or Down from the last row: the line above or below the table (a new one
// when the table ends the document).
void MarkdownView::leaveTable(int first, bool down, bool keepAnchor) {
    const QTextCursor::MoveMode mode = keepAnchor ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
    QTextCursor c = textCursor();
    if (down) {
        const QTextBlock last = document()->findBlockByNumber(layout_->tableLast(first));
        const QTextBlock after = last.next();
        if (after.isValid()) {
            c.setPosition(after.position(), mode);
        } else if (!keepAnchor) {
            QTextCursor edit(document());
            edit.setPosition(last.position() + last.length() - 1);
            edit.insertText(QStringLiteral("\n"));
            c.setPosition(edit.position());
        }
    } else {
        int n = first - 1;
        if (n > 0 && n == layout_->tableOptionsBlock(first)) --n;
        if (n < 0) return;
        const QTextBlock before = document()->findBlockByNumber(n);
        c.setPosition(before.position() + before.length() - 1, mode);
    }
    setTextCursor(c);
    ensureCursorVisible();
}

// Backspace, Delete or typing over a selection of several cells empties their text and keeps
// the pipes. Returns false when the selection is inside one cell (or not in a table).
bool MarkdownView::clearTableSelection() {
    QTextCursor c = textCursor();
    if (!c.hasSelection()) return false;
    const int from = c.selectionStart();
    const int to = c.selectionEnd();
    const MdLayout::Cell a = layout_->tableCellAt(from);
    const MdLayout::Cell b = layout_->tableCellAt(to);
    if (!a.valid() || !b.valid() || a.first != b.first) return false;
    if (a.row == b.row && a.column == b.column && from >= a.begin && to <= a.end) return false;
    const int columns = layout_->tableColumnCount(a.first);
    QList<std::pair<int, int>> ranges;
    for (int r = a.row; r <= b.row; ++r) {
        for (int k = 0; k < columns; ++k) {
            const MdLayout::Cell cell = layout_->tableCell(a.first, r, k);
            const int s = std::max(from, cell.begin);
            const int e = std::min(to, cell.end);
            if (e > s) ranges.append({s, e});
        }
    }
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (auto it = ranges.crbegin(); it != ranges.crend(); ++it) {
        edit.setPosition(it->first);
        edit.setPosition(it->second, QTextCursor::KeepAnchor);
        edit.removeSelectedText();
    }
    edit.endEditBlock();
    const MdLayout::Cell start = layout_->tableCellAt(from);
    c.setPosition(start.valid() ? std::clamp(from, start.begin, start.end) : from);
    setTextCursor(c);
    return true;
}

namespace {

// Where the caret may be in `cell`: in its text, or after it over spaces just typed (one of the
// spaces before the pipe stays padding); `position` brought there otherwise.
int caretInCell(const QTextDocument* document, const MdLayout::Cell& cell, int position) {
    if (position >= cell.begin && position <= cell.end) return position;
    if (position > cell.end && !cell.missing && cell.begin < cell.end) {
        // A space typed at the end of the text is not padding yet: the next letter goes after it.
        const QTextBlock block = document->findBlock(cell.end);
        if (position - block.position() <= table::typedSpacesEnd(block.text(), cell.end - block.position())) return position;
    }
    return std::clamp(position, cell.begin, cell.end);
}

}  // namespace

// Text typed or pasted into the cell under the caret: one line, pipes escaped. An empty cell
// gets it between spaces ("| text |"); a cell that the row lacks is added first.
void MarkdownView::insertIntoCell(const QString& typed) {
    bool joined = clearTableSelection();
    QTextCursor c = textCursor();
    MdLayout::Cell cell = layout_->tableCellAt(c.position());
    if (!cell.valid()) {
        c.insertText(typed);
        return;
    }
    if (cell.missing) {
        QTextCursor pad(document());
        if (joined) pad.joinPreviousEditBlock();
        else pad.beginEditBlock();
        replaceLine(pad, c.blockNumber(), table::padRow(c.block().text(), layout_->tableColumnCount(cell.first)));
        pad.endEditBlock();
        joined = true;
        cell = layout_->tableCell(cell.first, cell.row, cell.column);
        c = textCursor();
    }
    const QString text = table::cellText(typed);
    if (joined) c.joinPreviousEditBlock();
    else c.beginEditBlock();
    if (c.hasSelection()) c.removeSelectedText();
    if (cell.begin == cell.end) {
        const QTextBlock block = document()->findBlock(cell.begin);
        const QString line = block.text();
        int s = cell.begin - block.position();
        while (s > 0 && line.at(s - 1) == u' ') --s;
        c.setPosition(block.position() + s);
        c.setPosition(cell.begin, QTextCursor::KeepAnchor);
        c.insertText(u' ' + text + u' ');
        c.setPosition(block.position() + s + 1 + int(text.size()));
    } else {
        c.setPosition(caretInCell(document(), cell, c.position()));
        c.insertText(text);
    }
    c.endEditBlock();
    setTextCursor(c);
}

// Keys in a table drawn as a grid. Returns true when handled.
bool MarkdownView::tableKey(QKeyEvent* event) {
    QTextCursor c = textCursor();
    if (layout_->sourceMode() || !layout_->tableShowsGrid(c.blockNumber())) return false;
    MdLayout::Cell cell = layout_->tableCellAt(c.position());
    if (!cell.valid() || layout_->tableFirst(document()->findBlock(c.anchor()).blockNumber()) != cell.first) return false;
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    const bool shift = mods == Qt::ShiftModifier;
    const QTextCursor::MoveMode mode = shift ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
    const int rows = layout_->tableRowCount(cell.first);
    const int columns = layout_->tableColumnCount(cell.first);
    // The caret between two cells (where only a click outside the text or a search puts it)
    // goes into the cell first, so that nothing is typed among the pipes.
    if (!c.hasSelection() && caretInCell(document(), cell, c.position()) != c.position()) {
        c.setPosition(caretInCell(document(), cell, c.position()));
        setTextCursor(c);
    }
    auto moveTo = [&](int position) {
        c.setPosition(position, mode);
        setTextCursor(c);
        ensureCursorVisible();
    };

    switch (event->key()) {
    case Qt::Key_Tab:
        if (mods != Qt::NoModifier) break;
        if (cell.column + 1 < columns) {
            goToTableCell(cell.first, cell.row, cell.column + 1, true);
        } else if (cell.row + 1 < rows) {
            goToTableCell(cell.first, cell.row + 1, 0, true);
        } else {
            insertTableRow(cell.first, cell.row, true);  // Tab in the last cell adds a row
            goToTableCell(cell.first, cell.row + 1, 0, false);
        }
        return true;
    case Qt::Key_Backtab:
        if (cell.column > 0) goToTableCell(cell.first, cell.row, cell.column - 1, true);
        else if (cell.row > 0) goToTableCell(cell.first, cell.row - 1, columns - 1, true);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        // The cell below (a new row after the last one); Shift+Enter, the cell above.
        if (mods == Qt::ShiftModifier) {
            if (cell.row > 0) goToTableCell(cell.first, cell.row - 1, cell.column, false);
            return true;
        }
        if (mods != Qt::NoModifier) break;
        if (cell.row + 1 >= rows) insertTableRow(cell.first, cell.row, true);
        goToTableCell(cell.first, cell.row + 1, cell.column, false);
        return true;
    case Qt::Key_Up:
    case Qt::Key_Down: {
        if (mods != Qt::NoModifier && mods != Qt::ShiftModifier) break;
        const bool down = event->key() == Qt::Key_Down;
        const int target = layout_->tableVerticalMove(c.position(), down);
        if (target >= 0) moveTo(target);
        else leaveTable(cell.first, down, shift);
        return true;
    }
    case Qt::Key_Left:
    case Qt::Key_Right: {
        if (mods != Qt::NoModifier && mods != Qt::ShiftModifier) break;
        if (c.hasSelection() && !shift) break;  // collapses the selection, as usual
        const bool right = event->key() == Qt::Key_Right;
        if (right ? c.position() < cell.end : c.position() > cell.begin) break;  // inside the text
        int r = cell.row;
        int k = cell.column + (right ? 1 : -1);
        if (k >= columns) {
            k = 0;
            ++r;
        } else if (k < 0) {
            k = columns - 1;
            --r;
        }
        if (r < 0 || r >= rows) {
            leaveTable(cell.first, right, shift);
            return true;
        }
        const MdLayout::Cell next = layout_->tableCell(cell.first, r, k);
        moveTo(right ? next.begin : next.end);
        return true;
    }
    case Qt::Key_Backspace:
    case Qt::Key_Delete:
        if (c.hasSelection()) return clearTableSelection();
        if (mods & (Qt::ControlModifier | Qt::MetaModifier)) break;
        // The pipes stay: nothing to delete at the edges of a cell.
        if (event->key() == Qt::Key_Backspace ? c.position() <= cell.begin : c.position() >= cell.end) return true;
        break;
    default:
        break;
    }

    const QString text = event->text();
    if (!text.isEmpty() && text.at(0).isPrint() && !(mods & (Qt::ControlModifier | Qt::MetaModifier))) {
        cell = layout_->tableCellAt(c.position());
        const bool plain = !text.contains(u'|') && !cell.missing && cell.begin < cell.end &&
                           !(c.hasSelection() && layout_->tableCellAt(c.anchor()).column != cell.column);
        if (plain) return false;  // typed as usual
        insertIntoCell(text);
        return true;
    }
    return false;
}

void MarkdownView::insertTable(int columns, int rows) {
    QTextCursor c = textCursor();
    const QTextBlock block = c.block();
    const QString prefix = table::linePrefix(block.text());
    const QStringList lines =
        table::newTable(columns, rows, prefix, [](int n) { return tr("Column %1").arg(n); });
    c.beginEditBlock();
    int header = block.blockNumber();
    if (block.text().trimmed().isEmpty() || block.text() == prefix) {
        replaceLine(c, header, lines.join(u'\n'));
    } else {
        // After the current line, apart from it.
        c.setPosition(block.position() + block.length() - 1);
        c.insertText(QStringLiteral("\n") + prefix + QStringLiteral("\n") + lines.join(u'\n'));
        header += 2;
    }
    // A line of text right after a table would be one more row.
    const QTextBlock last = document()->findBlockByNumber(header + int(lines.size()) - 1);
    if (last.next().isValid() && !last.next().text().trimmed().isEmpty()) {
        c.setPosition(last.position() + last.length() - 1);
        c.insertText(QStringLiteral("\n"));
    }
    c.endEditBlock();
    goToTableCell(header, 0, 0, true);
}

void MarkdownView::insertTableRow(int first, int row, bool below) {
    const int rows = layout_->tableRowCount(first);
    const int columns = layout_->tableColumnCount(first);
    if (rows == 0 || row < 0 || row >= rows) return;
    const QString line = table::emptyRow(document()->findBlockByNumber(first).text(), columns);
    QTextCursor c(document());
    c.beginEditBlock();
    if (below || row == 0) {  // nothing goes above the header
        const QTextBlock b = document()->findBlockByNumber(row == 0 ? first + 1 : first + 1 + row);
        c.setPosition(b.position() + b.length() - 1);
        c.insertText(QStringLiteral("\n") + line);
    } else {
        const QTextBlock b = document()->findBlockByNumber(first + 1 + row);
        c.setPosition(b.position());
        c.insertText(line + QStringLiteral("\n"));
    }
    c.endEditBlock();
}

void MarkdownView::removeTableRow(int first, int row) {
    if (row < 1 || row >= layout_->tableRowCount(first)) return;  // the header stays
    const QTextBlock b = document()->findBlockByNumber(first + 1 + row);
    QTextCursor c(document());
    c.beginEditBlock();
    c.setPosition(b.position() - 1);
    c.setPosition(b.position() + b.length() - 1, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    c.endEditBlock();
}

void MarkdownView::insertTableColumn(int first, int column, bool right) {
    const int last = layout_->tableLast(first);
    const int columns = layout_->tableColumnCount(first);
    if (last < 0 || column < 0 || column >= columns) return;
    const int at = right ? column + 1 : column;
    table::Options options = layout_->tableOptions(first);
    QTextCursor c(document());
    c.beginEditBlock();
    for (int n = first; n <= last; ++n)
        replaceLine(c, n, table::insertColumn(document()->findBlockByNumber(n).text(), at, n == first + 1));
    if (!options.widths.isEmpty()) {
        // The new column takes half of the one it was added beside.
        while (options.widths.size() < columns) options.widths.append(options.widths.last());
        options.widths[column] /= 2;
        options.widths.insert(at, options.widths[column]);
        setTableOptions(first, options);
    }
    c.endEditBlock();
}

void MarkdownView::removeTableColumn(int first, int column) {
    const int last = layout_->tableLast(first);
    const int columns = layout_->tableColumnCount(first);
    if (last < 0 || columns < 2 || column < 0 || column >= columns) return;
    table::Options options = layout_->tableOptions(first);
    QTextCursor c(document());
    c.beginEditBlock();
    for (int n = first; n <= last; ++n) replaceLine(c, n, table::removeColumn(document()->findBlockByNumber(n).text(), column));
    if (column < options.widths.size()) {
        options.widths.removeAt(column);
        setTableOptions(first, options);
    }
    c.endEditBlock();
}

void MarkdownView::setTableColumnAlignment(int first, int column, Align align) {
    if (layout_->tableFirst(first) != first) return;
    QTextCursor c(document());
    c.beginEditBlock();
    replaceLine(c, first + 1, table::setAlignment(document()->findBlockByNumber(first + 1).text(), column, align));
    c.endEditBlock();
}

// Writes the options line above the table (or removes it when the options are the default).
void MarkdownView::setTableOptions(int first, const table::Options& options) {
    if (layout_->tableFirst(first) != first) return;
    const int optionsBlock = layout_->tableOptionsBlock(first);
    const QTextBlock header = document()->findBlockByNumber(first);
    const QString prefix = table::linePrefix(header.text());
    QTextCursor c(document());
    c.beginEditBlock();
    if (optionsBlock >= 0) {
        const QTextBlock line = document()->findBlockByNumber(optionsBlock);
        if (options.isDefault()) {
            c.setPosition(line.position());
            c.setPosition(header.position(), QTextCursor::KeepAnchor);
            c.removeSelectedText();
        } else {
            replaceLine(c, optionsBlock, table::optionsLine(options, prefix));
        }
    } else if (!options.isDefault()) {
        c.setPosition(header.position());
        c.insertText(table::optionsLine(options, prefix) + QStringLiteral("\n"));
    }
    c.endEditBlock();
}

void MarkdownView::tidyTable(int first) {
    const int last = layout_->tableLast(first);
    if (last < 0) return;
    QStringList lines;
    for (int n = first; n <= last; ++n) lines.append(document()->findBlockByNumber(n).text());
    const QStringList tidied = table::tidy(lines);
    QTextCursor c(document());
    c.beginEditBlock();
    for (int n = first; n <= last; ++n) replaceLine(c, n, tidied.value(n - first));
    c.endEditBlock();
}

void MarkdownView::removeTable(int first) {
    const int last = layout_->tableLast(first);
    if (last < 0) return;
    const int optionsBlock = layout_->tableOptionsBlock(first);
    const QTextBlock from = document()->findBlockByNumber(optionsBlock >= 0 ? optionsBlock : first);
    const QTextBlock to = document()->findBlockByNumber(last);
    QTextCursor c(document());
    c.beginEditBlock();
    int start = from.position();
    int end = to.position() + to.length() - 1;
    if (to.next().isValid()) ++end;  // the line break after it
    else if (start > 0) --start;     // or the one before
    c.setPosition(start);
    c.setPosition(end, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    c.endEditBlock();
}

// ---- TB-10: whole rows and columns ----

void MarkdownView::selectTableRows(int first, int from, int to) {
    if (layout_->tableFirst(first) != first) return;
    selectTableCells(first, std::min(from, to), std::max(from, to), 0, layout_->tableColumnCount(first) - 1);
    cellRows_ = true;
}

void MarkdownView::selectTableColumns(int first, int from, int to) {
    if (layout_->tableFirst(first) != first) return;
    selectTableCells(first, 0, layout_->tableRowCount(first) - 1, std::min(from, to), std::max(from, to));
    cellRows_ = false;
}

table::CellRange MarkdownView::tableCellSelection() const { return cells_; }

void MarkdownView::selectTableCells(int first, int row0, int row1, int column0, int column1) {
    const int rows = layout_->tableRowCount(first);
    const int columns = layout_->tableColumnCount(first);
    table::CellRange range{first, std::clamp(row0, 0, rows - 1), std::clamp(row1, 0, rows - 1),
                              std::clamp(column0, 0, columns - 1), std::clamp(column1, 0, columns - 1)};
    if (!range.valid()) return;
    cells_ = range;
    QColor background = palette().color(QPalette::Highlight);
    background.setAlpha(110);  // over the cell's own background, the text readable on it
    layout_->setCellSelection(range, background);
    // The text selection goes over them too, so that Copy is there (what it copies is the cells).
    const MdLayout::Cell a = layout_->tableCell(first, range.row0, range.column0);
    const MdLayout::Cell b = layout_->tableCell(first, range.row1, range.column1);
    QTextCursor c = textCursor();
    c.setPosition(a.begin);
    c.setPosition(std::max(a.begin, b.end), QTextCursor::KeepAnchor);
    settingCells_ = true;
    setTextCursor(c);
    settingCells_ = false;
    viewport()->update();
}

void MarkdownView::endCellSelection() {
    if (!cells_.valid()) return;
    cells_ = {};
    layout_->setCellSelection({}, {});
    viewport()->update();
}

QMimeData* MarkdownView::createMimeDataFromSelection() const {
    if (!cells_.valid()) return QTextEdit::createMimeDataFromSelection();
    // The cells as a spreadsheet takes them: tabs between cells, a line per row.
    QStringList lines;
    for (int r = cells_.row0; r <= cells_.row1; ++r) {
        QStringList cells;
        for (int k = cells_.column0; k <= cells_.column1; ++k) {
            const MdLayout::Cell cell = layout_->tableCell(cells_.first, r, k);
            QString text;
            if (cell.valid() && !cell.missing && cell.end > cell.begin) {
                QTextCursor c(document());
                c.setPosition(cell.begin);
                c.setPosition(cell.end, QTextCursor::KeepAnchor);
                text = c.selectedText().trimmed().replace(QStringLiteral("\\|"), QStringLiteral("|"));
            }
            cells.append(text);
        }
        lines.append(cells.join(u'\t'));
    }
    auto* data = new QMimeData;
    data->setText(lines.join(u'\n'));
    return data;
}

bool MarkdownView::emptySelectedCells() {
    if (!cells_.valid()) return false;
    const table::CellRange range = cells_;
    QList<std::pair<int, int>> ranges;
    for (int r = range.row0; r <= range.row1; ++r)
        for (int k = range.column0; k <= range.column1; ++k) {
            const MdLayout::Cell cell = layout_->tableCell(range.first, r, k);
            if (cell.valid() && !cell.missing && cell.end > cell.begin) ranges.append({cell.begin, cell.end});
        }
    std::sort(ranges.begin(), ranges.end());
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (auto it = ranges.crbegin(); it != ranges.crend(); ++it) {
        edit.setPosition(it->first);
        edit.setPosition(it->second, QTextCursor::KeepAnchor);
        edit.removeSelectedText();
    }
    edit.endEditBlock();
    // Still selected, for more (the cells are where they were).
    selectTableCells(range.first, range.row0, range.row1, range.column0, range.column1);
    return true;
}

void MarkdownView::copyText() {
    if (cells_.valid() || textCursor().hasSelection()) {
        QMimeData* data = createMimeDataFromSelection();
        if (data) QGuiApplication::clipboard()->setMimeData(data);
    }
}

void MarkdownView::cutText() {
    if (isReadOnly()) return copyText();
    if (cells_.valid()) {
        copyText();
        emptySelectedCells();
        return;
    }
    // A selection over several cells: their text goes, the pipes stay.
    if (textCursor().hasSelection()) {
        QMimeData* data = createMimeDataFromSelection();
        if (clearTableSelection()) {
            QGuiApplication::clipboard()->setMimeData(data);
            return;
        }
        delete data;
    }
    QTextEdit::cut();
}

void MarkdownView::sortTableRows(int first, int column, bool descending) {
    const int rows = layout_->tableRowCount(first);
    if (layout_->tableFirst(first) != first || rows < 3) return;
    struct Line {
        QString key;
        QString text;
    };
    QList<Line> lines;
    for (int r = 1; r < rows; ++r) {
        const MdLayout::Cell cell = layout_->tableCell(first, r, column);
        QString key;
        if (cell.valid() && !cell.missing && cell.end > cell.begin) {
            QTextCursor c(document());
            c.setPosition(cell.begin);
            c.setPosition(cell.end, QTextCursor::KeepAnchor);
            key = c.selectedText().trimmed();
        }
        lines.append({key, document()->findBlockByNumber(first + 1 + r).text()});
    }
    std::stable_sort(lines.begin(), lines.end(), [&](const Line& a, const Line& b) {
        if (a.key.isEmpty() != b.key.isEmpty()) return b.key.isEmpty();  // empty last, either way
        const int order = table::naturalCompare(a.key, b.key);
        return descending ? order > 0 : order < 0;
    });
    endCellSelection();
    QTextCursor c(document());
    c.beginEditBlock();
    for (int r = 1; r < rows; ++r) {
        const int block = first + 1 + r;
        if (document()->findBlockByNumber(block).text() != lines[r - 1].text) replaceLine(c, block, lines[r - 1].text);
    }
    c.endEditBlock();
}

QMenu* MarkdownView::createTableMenu(int first, int row, int column, QWidget* parent) {
    auto* menu = new QMenu(tr("Table"), parent);
    menu->setObjectName(QStringLiteral("tableMenu"));
    const int rows = layout_->tableRowCount(first);
    const int columns = layout_->tableColumnCount(first);
    row = std::clamp(row, 0, std::max(0, rows - 1));
    column = std::clamp(column, 0, std::max(0, columns - 1));
    const table::Options options = layout_->tableOptions(first);
    auto add = [&](QMenu* to, const char* name, const QString& text, std::function<void()> fn) {
        QAction* action = to->addAction(text);
        action->setObjectName(QLatin1StringView(name));
        connect(action, &QAction::triggered, this, [fn] { fn(); });
        return action;
    };

    const bool byDefault = layout_->tablesWrapByDefault();
    const bool wraps = options.wraps(byDefault);
    QAction* wrap = add(menu, "tableWrap", tr("Wrap Text in Cells"), [this, first, options, wraps, byDefault] {
        setTableOptions(first, options.wrapping(!wraps, byDefault));
    });
    wrap->setCheckable(true);
    wrap->setChecked(wraps);
    // TB-09: every table, in the settings (a table's own choice still wins).
    QAction* wrapAll = add(menu, "tableWrapAll", tr("Wrap Text in All Tables"), [this, byDefault] {
        emit tablesWrapByDefaultRequested(!byDefault);
    });
    wrapAll->setCheckable(true);
    wrapAll->setChecked(byDefault);
    QAction* source = add(menu, "tableAsSource", tr("Edit Tables as Markdown"), [this] { setTablesAsSource(!tablesAsSource()); });
    source->setCheckable(true);
    source->setChecked(tablesAsSource());
    menu->addSeparator();
    add(menu, "tableRowAbove", tr("Insert Row Above"), [this, first, row] { insertTableRow(first, row, false); })
        ->setEnabled(row > 0);
    add(menu, "tableRowBelow", tr("Insert Row Below"), [this, first, row] { insertTableRow(first, row, true); });
    add(menu, "tableColumnLeft", tr("Insert Column Left"), [this, first, column] { insertTableColumn(first, column, false); });
    add(menu, "tableColumnRight", tr("Insert Column Right"), [this, first, column] { insertTableColumn(first, column, true); });
    menu->addSeparator();
    // TB-10: with whole rows or columns selected, all of them.
    const table::CellRange selected = cells_.first == first ? cells_ : table::CellRange{};
    const bool manyRows = selected.valid() && cellRows_ && selected.row1 > selected.row0;
    const bool manyColumns = selected.valid() && !cellRows_ && selected.column1 > selected.column0;
    if (manyRows) {
        const int from = std::max(1, selected.row0), to = selected.row1;
        add(menu, "tableDeleteRow", tr("Delete Rows"), [this, first, from, to] {
            QTextCursor c(document());
            c.beginEditBlock();
            for (int r = to; r >= from; --r) removeTableRow(first, r);
            c.endEditBlock();
        })->setEnabled(to >= from);
    } else {
        add(menu, "tableDeleteRow", tr("Delete Row"), [this, first, row] { removeTableRow(first, row); })->setEnabled(row > 0);
    }
    if (manyColumns) {
        const int from = selected.column0, to = selected.column1;
        add(menu, "tableDeleteColumn", tr("Delete Columns"), [this, first, from, to] {
            QTextCursor c(document());
            c.beginEditBlock();
            for (int k = to; k >= from; --k) removeTableColumn(first, k);
            c.endEditBlock();
        })->setEnabled(to - from + 1 < columns);
    } else {
        add(menu, "tableDeleteColumn", tr("Delete Column"), [this, first, column] { removeTableColumn(first, column); })
            ->setEnabled(columns > 1);
    }
    add(menu, "tableDelete", tr("Delete Table"), [this, first] { removeTable(first); });
    menu->addSeparator();
    // TB-10.
    add(menu, "tableSelectRow", tr("Select Row"), [this, first, row] { selectTableRows(first, row, row); });
    add(menu, "tableSelectColumn", tr("Select Column"), [this, first, column] { selectTableColumns(first, column, column); });
    add(menu, "tableSortAscending", tr("Sort Rows by This Column, A to Z"), [this, first, column] {
        sortTableRows(first, column, false);
    })->setEnabled(rows > 2);
    add(menu, "tableSortDescending", tr("Sort Rows by This Column, Z to A"), [this, first, column] {
        sortTableRows(first, column, true);
    })->setEnabled(rows > 2);
    menu->addSeparator();

    QMenu* align = menu->addMenu(tr("Align Column"));
    align->setObjectName(QStringLiteral("tableAlignMenu"));
    const LineInfo* header = layout_->lineInfo(first);
    const Align current = header && column < header->cells.size() ? header->cells.at(column).align : Align::None;
    const std::pair<Align, QString> aligns[] = {{Align::None, tr("Default")},
                                                {Align::Left, tr("Left")},
                                                {Align::Center, tr("Center")},
                                                {Align::Right, tr("Right")}};
    auto* group = new QActionGroup(align);
    for (const auto& [value, label] : aligns) {
        QAction* action = add(align, "tableAlign", label, [this, first, column, value] { setTableColumnAlignment(first, column, value); });
        action->setCheckable(true);
        action->setChecked(value == current);
        group->addAction(action);
    }

    QMenu* widths = menu->addMenu(tr("Column Widths"));
    widths->setObjectName(QStringLiteral("tableWidthsMenu"));
    add(widths, "tableFitWidths", tr("Fit to Contents"), [this, first, options] {
        table::Options changed = options;
        changed.widths.clear();
        setTableOptions(first, changed);
    })->setEnabled(!options.widths.isEmpty());
    const QList<qreal> pixels = layout_->tableColumnWidths(first);
    const qreal available = layout_->contentWidth();
    add(widths, "tableEvenWidths", tr("Distribute Evenly"), [this, first, options, pixels, available] {
        qreal total = 0;
        for (qreal w : pixels) total += w;
        table::Options changed = options;
        changed.widths.clear();
        for (qsizetype c = 0; c < pixels.size(); ++c) changed.widths.append(std::round(total / available * 1000 / pixels.size()) / 10);
        setTableOptions(first, changed);
    });
    add(widths, "tableFullWidth", tr("Full Width"), [this, first, options, pixels] {
        qreal total = 0;
        for (qreal w : pixels) total += w;
        table::Options changed = options;
        changed.widths.clear();
        for (qreal w : pixels) changed.widths.append(std::round(w / std::max<qreal>(1, total) * 1000) / 10);
        setTableOptions(first, changed);
    });
    menu->addSeparator();
    add(menu, "tableTidy", tr("Tidy Up Markdown"), [this, first] { tidyTable(first); });
    return menu;
}

void MarkdownView::showTableButton(int first) {
    if (first < 0 || layout_->sourceMode() || isReadOnly()) {
        if (tableButton_) tableButton_->hide();
        buttonTable_ = -1;
        return;
    }
    if (!tableButton_) {
        tableButton_ = new QToolButton(viewport());
        tableButton_->setObjectName(QStringLiteral("tableButton"));
        tableButton_->setText(QStringLiteral("⋯"));
        tableButton_->setToolTip(tr("Table Options"));
        tableButton_->setAutoRaise(true);
        tableButton_->setFocusPolicy(Qt::NoFocus);
        tableButton_->setCursor(Qt::ArrowCursor);
        tableButton_->setFixedSize(24, 24);
        connect(tableButton_, &QToolButton::clicked, this, [this] {
            if (buttonTable_ < 0) return;
            int row = hoverRow_;
            int column = hoverColumn_;
            const MdLayout::Cell caret = layout_->tableCellAt(textCursor().position());
            if (caret.valid() && caret.first == buttonTable_) {
                row = caret.row;
                column = caret.column;
            }
            QMenu* menu = createTableMenu(buttonTable_, row, column, this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(tableButton_->mapToGlobal(QPoint(0, tableButton_->height())));
        });
    }
    buttonTable_ = first;
    // Beside the top right corner of the table, or above it when there is no room beside it.
    const QRectF rect = layout_->tableRect(first);
    const QSize size = tableButton_->size();
    QPointF at = rect.topRight() + QPointF(6, 0);
    if (at.x() + size.width() + 16 > viewport()->width() + horizontalScrollBar()->value())  // 16: overlay scroll bars
        at = rect.topRight() - QPointF(size.width(), size.height() + 2);
    at -= QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value());
    tableButton_->move(at.toPoint());
    tableButton_->show();
    tableButton_->raise();
}

void MarkdownView::mouseReleaseEvent(QMouseEvent* event) {
    if (cellDrag_) {
        cellDrag_ = false;
        event->accept();
        return;
    }
    if (dragTable_ >= 0) {
        // The new widths go into the table's options line, as percentages of the text width.
        const int first = dragTable_;
        dragTable_ = -1;
        const QList<qreal> widths = layout_->tableColumnWidths(first);
        layout_->previewTableWidths(first, {});
        if (widths != dragWidths_) {
            const qreal available = layout_->contentWidth();
            table::Options options = layout_->tableOptions(first);
            options.widths.clear();
            for (qreal w : widths) options.widths.append(std::round(w / available * 1000) / 10);
            setTableOptions(first, options);
        }
        event->accept();
        return;
    }
    QTextEdit::mouseReleaseEvent(event);
}

void MarkdownView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !isReadOnly()) {
        // Double click on a column border: the widths follow the text again.
        const MdLayout::TableHit hit = layout_->tableAt(documentPosition(event->position()));
        if (hit.border >= 0) {
            table::Options options = layout_->tableOptions(hit.first);
            options.widths.clear();
            setTableOptions(hit.first, options);
            event->accept();
            return;
        }
    }
    QTextEdit::mouseDoubleClickEvent(event);
}

void MarkdownView::contextMenuEvent(QContextMenuEvent* event) {
    const QPoint at = event->reason() == QContextMenuEvent::Mouse ? event->pos() : cursorRect().center();
    QMenu* menu = createStandardContextMenu(documentPosition(at).toPoint());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (!layout_->sourceMode() && !isReadOnly()) {
        const MdLayout::TableHit hit = layout_->tableAt(documentPosition(at));
        int first = hit.first;
        int row = hit.row;
        int column = hit.column;
        if (!hit.valid()) {
            const MdLayout::Cell cell = layout_->tableCellAt(cursorForPosition(at).position());
            first = cell.first;
            row = cell.row;
            column = cell.column;
        }
        QAction* top = menu->actions().value(0);
        if (first >= 0) {
            QMenu* tableMenu = createTableMenu(first, row, column, menu);
            menu->insertActions(top, tableMenu->actions());
        } else {
            auto* insert = new QAction(tr("Insert Table"), menu);
            insert->setObjectName(QStringLiteral("insertTable"));
            connect(insert, &QAction::triggered, this, [this] { insertTable(); });
            menu->insertAction(top, insert);
        }
        menu->insertSeparator(top);
    }
    menu->popup(event->globalPos());
}

bool MarkdownView::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        // The whole text of a cell that does not fit in its column.
        auto* help = static_cast<QHelpEvent*>(event);
        const QString text = layout_->clippedCellText(documentPosition(help->pos()));
        if (text.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), text, viewport());
        return true;
    }
    return QTextEdit::viewportEvent(event);
}

}  // namespace plumamd
