// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MarkdownView.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QUrl>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QMimeData>
#include <QMouseEvent>
#include <QSaveFile>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QThreadPool>

#include "markdown/MdLayout.h"

namespace plumamd {

MarkdownView::MarkdownView(QWidget* parent) : QTextEdit(parent) {
    setAcceptRichText(false);
    setLineWrapMode(QTextEdit::NoWrap);  // wrapping is done by MdLayout
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    QFont text = QApplication::font();
    text.setPointSizeF(15);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(13);
    document()->setDefaultFont(text);

    layout_ = new MdLayout(document());
    layout_->setFonts(text, mono);
    layout_->setColors(palette());
    document()->setDocumentLayout(layout_);

    connect(this, &QTextEdit::cursorPositionChanged, this, &MarkdownView::updateActiveRange);
    connect(this, &QTextEdit::selectionChanged, this, &MarkdownView::updateActiveRange);
}

void MarkdownView::prepareFontsInBackground() {
    QThreadPool::globalInstance()->start([] {
        // Text layout works on any thread; the font fallback caches it fills are shared.
        QFont font = QApplication::font();
        font.setPointSizeF(15);
        QTextLayout layout(QStringLiteral("Aa ñ é ü — “” 日本語 中文 한국어 русский ελληνικά עברית العربية हिन्दी ไทย 🎉✅👍"), font);
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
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

void MarkdownView::setSourceMode(bool on) {
    layout_->setSourceMode(on);
    ensureCursorVisible();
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
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        layout_->setColors(palette());
    }
}

void MarkdownView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QPointF docPos = event->position() + QPointF(horizontalScrollBar()->value(),
                                                           verticalScrollBar()->value());
        if (layout_->remoteImageAt(docPos)) {
            layout_->setRemoteImagesAllowed(true);  // MD-07: only after the user asks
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

}  // namespace plumamd
