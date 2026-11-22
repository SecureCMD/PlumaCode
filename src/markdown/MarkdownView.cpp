// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MarkdownView.h"

#include <algorithm>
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
    applyTheme(plumacode::Theme::builtin(systemIsDark()));

    connect(this, &QTextEdit::cursorPositionChanged, this, &MarkdownView::updateActiveRange);
    connect(this, &QTextEdit::selectionChanged, this, &MarkdownView::updateActiveRange);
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
    layout_->setTheme(theme);
    document()->setDefaultFont(layout_->textFont());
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
    // A pointing hand over links while Cmd/Ctrl is held, as a hint that clicking opens them.
    if (event->buttons() == Qt::NoButton) {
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
    layout_->setActiveRange(first.position(), last.position() + last.length() - 1);
}

void MarkdownView::resizeEvent(QResizeEvent* event) {
    QTextEdit::resizeEvent(event);
    layout_->setViewportWidth(viewport()->width());
}

void MarkdownView::changeEvent(QEvent* event) {
    QTextEdit::changeEvent(event);
}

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
        const QPointF docPos = event->position() + QPointF(horizontalScrollBar()->value(),
                                                           verticalScrollBar()->value());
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
    // Markdown is plain text: never insert rich text.
    if (source->hasText()) insertPlainText(source->text());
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

}  // namespace plumamd
