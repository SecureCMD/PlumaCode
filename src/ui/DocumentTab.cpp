// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "ui/DocumentTab.h"

#include <QAccessible>
#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProgressBar>
#include <QTextDocument>
#include <QLayout>
#include <QScrollBar>
#include <QSemaphore>
#include <QSignalBlocker>
#include <QThread>
#include <QThreadPool>
#include <QTimeZone>
#include <QTimer>
#include <QVBoxLayout>

#include <ILoader.h>
#include <Scintilla.h>

#include <atomic>
#include <climits>
#include <cstring>

#include "core/JsonFormat.h"
#include "core/SystemMemory.h"
#include "editor/EditorView.h"
#include "editor/LargeTextView.h"
#include "ui/ChangeMarkers.h"
#include "ui/ConflictMarkers.h"
#include "fs/FileSystem.h"
#include "fs/Paths.h"
#include "remote/Connection.h"
#include "remote/RemotePath.h"
#include "markdown/MarkdownView.h"
#include "markdown/MdLayout.h"
#include "ui/HexEditor.h"
#include "ui/HexView.h"
#include "ui/ImagePreview.h"
#include "pdf/PdfView.h"
#include "ui/InfoBar.h"
#include "ui/MarkdownTarget.h"

using plumacode::Encoding;
using plumacode::LineEnding;

namespace {

constexpr qsizetype kBinaryProbeBytes = 8 * 1024;
qint64 backgroundThreshold = 1024 * 1024;
qint64 markdownLimit = 5 * 1024 * 1024;  // MD-NF-6
// JS-06: the longest line the code editor is given. Scintilla lays a line out whole at each key
// (about 0.45 s a MB of non-ASCII text): longer ones are shown in the large file view.
qint64 jsonLongLineBytes = 256 * 1024;
constexpr qint64 kLongLineScanLimit = qint64(1) << 30;  // larger files: JS-04 asks first

// The longest run of bytes without '\n' in `text`, carrying `run` from the text before.
qint64 longestLine(QByteArrayView text, qint64& run) {
    qint64 longest = 0;
    const char* p = text.data();
    const char* const end = p + text.size();
    while (p < end) {
        const auto* nl = static_cast<const char*>(std::memchr(p, '\n', size_t(end - p)));
        if (!nl) {
            run += end - p;
            break;
        }
        longest = std::max(longest, run + (nl - p));
        run = 0;
        p = nl + 1;
    }
    return std::max(longest, run);
}

qint64 longestLine(QByteArrayView text) {
    qint64 run = 0;
    return longestLine(text, run);
}

// The longest line of a file, in bytes; -1 if it cannot be read.
qint64 longestLineOf(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return -1;
    std::vector<char> data(size_t(1) << 20);
    qint64 longest = 0, run = 0;
    for (;;) {
        const qint64 n = file.read(data.data(), qint64(data.size()));
        if (n < 0) return -1;
        if (n == 0) return longest;
        longest = std::max(longest, longestLine(QByteArrayView(data.data(), n), run));
    }
}

// The start of a file is UTF-8 (the large file view shows the bytes as UTF-8).
bool startsAsUtf8(QByteArray start) {
    if (start.startsWith("\xFF\xFE") || start.startsWith("\xFE\xFF")) return false;  // UTF-16
    // Not a character cut at the end of the sample.
    int cut = 0;
    while (cut < 4 && cut < start.size() && (uchar(start[start.size() - 1 - cut]) & 0xC0) == 0x80) ++cut;
    if (cut < start.size() && uchar(start[start.size() - 1 - cut]) >= 0xC0) start.chop(cut + 1);
    return QByteArrayView(start).isValidUtf8();
}

bool isMarkdownLanguage(const Language& language) {
    return language.lexer && qstrcmp(language.lexer, "markdown") == 0;
}

void releaseDocument(void* document) {
    if (document) static_cast<Scintilla::IDocumentEditable*>(document)->Release();
}

QString notValidIn(Encoding encoding) {
    return DocumentTab::tr("The file is not valid %1.").arg(QLatin1StringView(plumacode::encodingName(encoding)));
}

// Feeds bytes into a Scintilla loader. Runs on the GUI thread for small files and on a pool
// thread for large ones. Returns the format, or nullopt with `error` set (or cancelled).
std::optional<plumacode::TextFormat> decodeBytes(QByteArrayView bytes, Scintilla::ILoader* loader,
                                                 const plumacode::DecodeOptions& options,
                                                 const std::function<bool(qsizetype consumed)>& keepGoing,
                                                 QString& error) {
    bool failed = false;
    std::optional<plumacode::TextFormat> format =
        plumacode::decodeToUtf8(bytes, options, [&](QByteArrayView utf8, qsizetype consumed) {
            if (loader->AddData(utf8.data(), utf8.size()) != SC_STATUS_OK) {
                failed = true;
                return false;
            }
            return keepGoing(consumed);
        });
    if (failed) error = DocumentTab::tr("Not enough memory to open the file.");
    else if (!format && options.encoding) error = notValidIn(*options.encoding);
    return format;
}

// The same for a local file, mapped instead of copied when it can be.
std::optional<plumacode::TextFormat> decodeInto(QFile& file, Scintilla::ILoader* loader,
                                                const plumacode::DecodeOptions& options,
                                                const std::function<bool(qsizetype consumed)>& keepGoing,
                                                QString& error) {
    const qint64 size = file.size();
    uchar* mapped = size > 0 ? file.map(0, size) : nullptr;
    if (mapped) {
        auto format = decodeBytes(QByteArrayView(reinterpret_cast<const char*>(mapped), size), loader, options, keepGoing, error);
        file.unmap(mapped);
        return format;
    }
    const QByteArray buffer = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        error = file.errorString();
        return std::nullopt;
    }
    return decodeBytes(buffer, loader, options, keepGoing, error);
}

DocumentTab::DiskStamp localStamp(const QString& path) {
    const QFileInfo info(path);
    DocumentTab::DiskStamp stamp;
    stamp.exists = info.exists();
    if (stamp.exists) {
        stamp.isDir = info.isDir();
        stamp.size = info.size();
        stamp.modified = info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch() * 1000000;
    }
    return stamp;
}

}  // namespace

// A background load. The GUI thread owns the tab; the worker only touches the job and the
// loader, and reports back through the application object. `done` has a permit whenever no
// worker holds the loader: a remote file is downloaded first, with no worker yet.
struct DocumentTab::LoadJob {
    std::atomic<bool> cancelled{false};
    std::atomic<qint64> consumed{0};
    std::atomic<qint64> total{1};
    QSemaphore done;
};

DocumentTab::DocumentTab(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    infoBar_ = new InfoBar(this);
    layout->addWidget(infoBar_);
    progress_ = new QProgressBar(this);
    progress_->setRange(0, 1000);
    progress_->setTextVisible(false);
    progress_->setMaximumHeight(4);
    progress_->hide();
    layout->addWidget(progress_);
    editor_ = new EditorView(this);
    layout->addWidget(editor_);
    setFocusProxy(editor_);

    connect(editor_, &ScintillaEditBase::savePointChanged, this, [this](bool) { emit modifiedChanged(); });
    connect(editor_, &ScintillaEditBase::updateUi, this, [this](Scintilla::Update) {
        emit caretMoved();
        // DG-09: arriving on a changed line, screen readers hear what changed there.
        const qint64 line = editor_->send(SCI_LINEFROMPOSITION, editor_->send(SCI_GETCURRENTPOS));
        if (line == announcedLine_) return;
        announcedLine_ = line;
        if (ChangeMarkers* changes = changeMarkers(); changes && editor_->hasFocus()) {
            if (const QString what = changes->describe(int(line)); !what.isEmpty()) {
                QAccessibleAnnouncementEvent event(editor_, what);
                QAccessible::updateAccessibility(&event);
            }
        }
    });
    // The text itself (Scintilla's notifyChange comes for fold levels and marks too: once a
    // line for a large file's folding).
    connect(editor_, &ScintillaEditBase::modified, this, [this](Scintilla::ModificationFlags type, auto...) {
        if (int(type) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) emit contentChanged();
    });
    // GT-40: conflicts git left in the file, with buttons to choose a side.
    conflicts_ = new ConflictMarkers(editor_);
    connect(this, &DocumentTab::loadFinished, conflicts_, &ConflictMarkers::schedule);
    connect(this, &DocumentTab::loadFinished, this, [this](bool ok) {
        if (ok) offerJsonFormat();
    });
    connect(this, &DocumentTab::documentReplaced, conflicts_, &ConflictMarkers::schedule);
}

DocumentTab::~DocumentTab() {
    if (primary_) primary_->views_.removeAll(this);
    cancelLoad();
    // A JSON being formatted stops at its next piece (the application waits for the pool on exit).
    if (reformat_) reformat_->cancelled = true;
}

DocumentTab* DocumentTab::viewOf(DocumentTab* document, QWidget* parent) {
    if (!document || !document->canHaveViews()) return nullptr;
    auto* view = new DocumentTab(parent);
    view->primary_ = document;
    document->views_.append(view);
    view->settings_ = document->settings_;
    view->theme_ = document->theme_;
    view->zoom_ = document->zoom_;
    view->shareDocument();
    // What the file does, the view shows: the title, the status bar.
    connect(document, &DocumentTab::modifiedChanged, view, &DocumentTab::modifiedChanged);
    connect(document, &DocumentTab::formatChanged, view, [view] {
        view->editor_->setLanguage(view->primary_->language());
        emit view->formatChanged();
    });
    connect(document, &DocumentTab::documentReplaced, view, [view] {
        const TextTarget::ViewState state = view->editor_->viewState();
        view->shareDocument();
        view->editor_->restoreViewState(state);
    });
    return view;
}

void DocumentTab::shareDocument() {
    const sptr_t document = primary_->editor_->send(SCI_GETDOCPOINTER);
    primary_->editor_->send(SCI_ADDREFDOCUMENT, 0, document);
    editor_->adoptSharedDocument(reinterpret_cast<void*>(document));
    editor_->setLanguage(primary_->language());
}

void DocumentTab::detachView() {
    if (primary_) {
        primary_->views_.removeAll(this);
        primary_->previews_.removeAll(this);
    }
}

DocumentTab* DocumentTab::previewOf(DocumentTab* document, QWidget* parent) {
    if (!document || document->isView() || !document->isMarkdown()) return nullptr;
    auto* preview = new DocumentTab(parent);
    preview->primary_ = document;
    preview->preview_ = true;
    document->previews_.append(preview);
    preview->settings_ = document->settings_;
    preview->theme_ = document->theme_;
    preview->zoom_ = document->zoom_;
    preview->ensureMarkdownView();
    preview->markdown_->setReadOnly(true);
    preview->showMarkdown(QString::fromUtf8(document->content()));
    preview->markdown_->setSourceMode(false);
    preview->previewTimer_ = new QTimer(preview);
    preview->previewTimer_->setSingleShot(true);
    preview->previewTimer_->setInterval(300);
    connect(preview->previewTimer_, &QTimer::timeout, preview, &DocumentTab::refreshPreview);
    connect(document, &DocumentTab::contentChanged, preview->previewTimer_, qOverload<>(&QTimer::start));
    connect(document, &DocumentTab::documentReplaced, preview, &DocumentTab::refreshPreview);
    connect(document, &DocumentTab::modifiedChanged, preview, &DocumentTab::modifiedChanged);
    connect(document, &DocumentTab::formatChanged, preview, &DocumentTab::formatChanged);
    // The caret's line in the document is shown in the preview.
    connect(document, &DocumentTab::caretMoved, preview, [preview, document] {
        if (!preview->markdownTarget_ || preview->hasFocus()) return;
        const QSignalBlocker block(preview->markdown_);
        preview->markdownTarget_->goToLine(document->caretLine(), 1);
    });
    return preview;
}

QList<DocumentTab*> DocumentTab::previews() const {
    QList<DocumentTab*> list;
    for (const QPointer<DocumentTab>& p : previews_)
        if (p) list.append(p);
    return list;
}

void DocumentTab::refreshPreview() {
    if (!preview_ || !primary_) return;
    QScrollBar* bar = markdown_->verticalScrollBar();
    const int at = bar->value();
    markdown_->setMarkdown(QString::fromUtf8(primary_->content()), markdownBase());
    markdown_->setSourceMode(false);
    bar->setValue(at);
}

QList<DocumentTab*> DocumentTab::views() const {
    QList<DocumentTab*> list;
    for (const QPointer<DocumentTab>& view : views_)
        if (view) list.append(view);
    return list;
}

QWidget* DocumentTab::viewport() const {
    if (imageActive_) return pdfShown_ ? pdf_->canvasViewport() : image_->canvasViewport();
    if (largeActive_) return large_->viewport();
    if (hexActive_) return hex_->view()->viewport();
    return markdownActive_ ? markdown_->viewport() : editor_->viewport();
}

QWidget* DocumentTab::activeView() const {
    if (imageActive_) return previewWidget();
    if (largeActive_) return large_;
    if (hexActive_) return hex_->view();
    return markdownActive_ ? static_cast<QWidget*>(markdown_) : editor_;
}

TextTarget* DocumentTab::textTarget() const {
    if (imageActive_) return nullptr;  // IM-01: no text to find in
    if (hexActive_) return nullptr;  // the hex editor has its own find and go-to bar (HX-07, HX-08)
    if (largeActive_) return nullptr;  // JS-05: so has the large file view
    return markdownActive_ ? static_cast<TextTarget*>(markdownTarget_.get()) : editor_;
}

qint64 DocumentTab::markdownSizeLimit() {
    return markdownLimit;
}

void DocumentTab::setMarkdownSizeLimit(qint64 bytes) {
    markdownLimit = bytes;
}

bool DocumentTab::wantsMarkdownView(qint64 size) const {
    return size <= markdownLimit;
}

QByteArray DocumentTab::content() const {
    if (hexActive_) return hex_->view()->buffer().bytes();
    // JS-05: not read whole (comparisons, blame and outlines see nothing).
    if (largeActive_) return {};
    return markdownActive_ ? markdown_->text().toUtf8() : editor_->content();
}

bool DocumentTab::holdsLargeTextInMemory() const {
    if (primary_) return primary_->holdsLargeTextInMemory();
    return largeActive_ && !large_->buffer().isFileBacked();
}

std::optional<QByteArray> DocumentTab::largeTextInMemory() const {
    if (!holdsLargeTextInMemory()) return std::nullopt;
    return document()->large_->buffer().bytes();
}

qint64 DocumentTab::contentSize() const {
    if (hexActive_) return hex_->view()->buffer().size();
    if (largeActive_) return large_->buffer().size();
    return markdownActive_ ? markdown_->text().size() : editor_->send(SCI_GETLENGTH);
}

int DocumentTab::caretLine() const {
    if (hexActive_) return 0;
    if (largeActive_) return int(std::min<qint64>(large_->caretLine().value_or(0), INT_MAX));
    return markdownActive_ ? markdown_->textCursor().blockNumber() + 1 : editor_->caretLine();
}

int DocumentTab::caretColumn() const {
    if (hexActive_) return 0;
    if (largeActive_) return int(std::min<qint64>(large_->caretColumn().value_or(0), INT_MAX));
    return markdownActive_ ? markdown_->textCursor().positionInBlock() + 1 : editor_->caretColumn();
}

qsizetype DocumentTab::selectedCharacters() const {
    if (largeActive_) return qsizetype(std::abs(large_->caret() - large_->anchor()));
    if (hexActive_) {
        const auto [start, end] = hex_->view()->selection();
        return qsizetype(end - start);
    }
    if (!markdownActive_) return editor_->selectedCharacters();
    const QString selected = markdown_->textCursor().selectedText();
    return selected.size() - std::count_if(selected.cbegin(), selected.cend(), [](QChar c) { return c.isHighSurrogate(); });
}

void DocumentTab::ensureMarkdownView() {
    if (markdown_) return;
    // The first Markdown document of the session: its fonts load on another thread meanwhile.
    if (plumamd::MarkdownView::instancesCreated() == 0) plumamd::MarkdownView::prepareFontsInBackground();
    markdown_ = new plumamd::MarkdownView(this);
    markdown_->hide();
    markdown_->setAccessibleName(accessibleTitle_);
    layout()->addWidget(markdown_);
    markdownTarget_ = std::make_unique<MarkdownTarget>(markdown_);
    applyMarkdownAppearance();
    QTextDocument* doc = markdown_->document();
    connect(doc, &QTextDocument::modificationChanged, this, [this] { emit modifiedChanged(); });
    connect(doc, &QTextDocument::contentsChanged, this, [this] {
        if (markdownActive_) emit contentChanged();
    });
    connect(markdown_, &QTextEdit::cursorPositionChanged, this, &DocumentTab::caretMoved);
    connect(markdown_, &QTextEdit::selectionChanged, this, &DocumentTab::caretMoved);
    connect(markdown_, &plumamd::MarkdownView::linkActivated, this, &DocumentTab::linkActivated);
    connect(markdown_, &plumamd::MarkdownView::remoteImagesAlwaysRequested, this, &DocumentTab::remoteImagesAlwaysRequested);
    connect(markdown_, &plumamd::MarkdownView::tablesWrapByDefaultRequested, this, &DocumentTab::tablesWrapByDefaultRequested);
    connect(markdown_, &plumamd::MarkdownView::appearanceToggleRequested, this, &DocumentTab::markdownAppearanceToggleRequested);
}

void DocumentTab::showMarkdown(const QString& text) {
    leaveImage();
    ensureMarkdownView();
    markdown_->setMarkdown(text, markdownBase());
    markdown_->setSourceMode(settings_.markdown.sourceByDefault);
    editor_->setContent({});  // the code editor does not keep a second copy
    const bool hadFocus = editor_->hasFocus();
    markdownActive_ = true;
    editor_->hide();
    markdown_->show();
    setFocusProxy(markdown_);
    if (hadFocus) markdown_->setFocus();
}

void DocumentTab::showCode(const QByteArray& utf8) {
    leaveImage();
    const bool hadFocus = markdown_ && markdown_->hasFocus();
    editor_->setContent(utf8);
    markdownActive_ = false;
    if (markdown_) {
        markdown_->hide();
        markdown_->setMarkdown({}, {});
    }
    editor_->show();
    setFocusProxy(editor_);
    if (hadFocus) editor_->setFocus();
}

bool DocumentTab::markdownSourceMode() const {
    return markdownActive_ && markdown_->sourceMode();
}

void DocumentTab::setMarkdownSourceMode(bool source) {
    if (markdownActive_) markdown_->setSourceMode(source);
}

bool DocumentTab::isMarkdown() const {
    if (primary_) return primary_->isMarkdown();
    return markdownActive_ || isMarkdownLanguage(language());
}

bool DocumentTab::toggleMarkdownMode(bool evenIfLarge) {
    if (primary_) return false;  // a view stays in the code editor (G-03)
    if (isLoading() || hexActive_ || largeActive_) return false;
    if (markdownActive_) {
        markdown_->setSourceMode(!markdown_->sourceMode());
        emit formatChanged();
        return true;
    }
    if (!isMarkdownLanguage(language())) return false;
    const QByteArray text = editor_->content();
    if (!evenIfLarge && !wantsMarkdownView(text.size())) {
        noticeLargeMarkdown(text.size());
        return false;
    }
    const bool dirty = isModified();
    const bool source = settings_.markdown.sourceByDefault;
    showMarkdown(QString::fromUtf8(text));
    markdown_->setSourceMode(source);
    viewDirty_ = dirty;  // the changes moved with the text
    emit modifiedChanged();
    emit formatChanged();
    return true;
}

void DocumentTab::noticeLargeMarkdown(qint64 size) {
    infoBar_->showMessage(tr("This Markdown file is %1 MB, more than the live preview handles (%2 MB): it is shown as "
                             "source code.")
                              .arg(double(size) / (1024 * 1024), 0, 'f', 1)
                              .arg(markdownLimit / (1024 * 1024)),
                          {{tr("Show Preview Anyway"), [this] { toggleMarkdownMode(true); }}, {tr("OK"), nullptr}});
}

DocumentTab::LoadResult DocumentTab::loadInHex(const QString& path, QString* error) {
    if (primary_) return primary_->loadInHex(path, error);
    QString message;
    const QString absolute = QFileInfo(path).absoluteFilePath();
    cancelLoad();
    const LoadResult result = loadHex(absolute, std::nullopt, localStamp(absolute), message);
    if (error) *error = message;
    return result;
}

qint64 DocumentTab::editorMemoryFor(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return 0;
    const QByteArray sample = file.read(1 << 20);
    if (plumacode::looksBinary(QByteArrayView(sample).first(std::min(sample.size(), kBinaryProbeBytes)))) return 0;
    const qint64 size = file.size();
    const qint64 lines = sample.isEmpty() ? 1 : (sample.count('\n') + 1) * (size / sample.size() + 1);
    // Measured: 1 GB of JSON in 60 million lines takes 3.3 GB (text, styles, line starts,
    // fold levels, the lines' layout).
    return 2 * size + 20 * lines;
}

qint64 DocumentTab::jsonLongLine() {
    return jsonLongLineBytes;
}

void DocumentTab::setJsonLongLine(qint64 bytes) {
    jsonLongLineBytes = bytes;
}

void DocumentTab::offerJsonFormat() {
    if (markdownActive_ || hexActive_ || largeActive_ || imageActive_ || path_ == keepInEditorPath_ || !editor_->language().lexer ||
        std::strcmp(editor_->language().lexer, "json") != 0)
        return;
    // Minified: few lines, one of them very long (Scintilla lays a line out whole at each change).
    const sptr_t lines = editor_->send(SCI_GETLINECOUNT);
    if (editor_->send(SCI_GETLENGTH) < jsonLongLineBytes || lines > 100000) return;
    sptr_t longest = 0;
    for (sptr_t line = 0; line < lines; ++line) longest = std::max(longest, editor_->send(SCI_LINELENGTH, line));
    if (longest < jsonLongLineBytes) return;
    infoBar_->showMessage(tr("This JSON has a line of %1 MB: typing in it is slow. Formatted, with a value on each line, "
                             "it is not.")
                              .arg(double(longest) / (1024 * 1024), 0, 'f', 1),
                          {{tr("Format JSON"), [this] { reformatJson(false); }},
                           // JS-05: or edit it as it is, where a long line is not slow.
                           {tr("Open in Large File View"), [this] { loadInLargeView(path_); }},
                           {tr("Keep It on One Line"), nullptr}});
}

void DocumentTab::reformatJson(bool minify) {
    if (primary_) {
        primary_->reformatJson(minify);
        return;
    }
    if (reformat_ || job_ || saving_ || markdownActive_ || hexActive_ || imageActive_ || locked_) return;
    const bool fromLarge = largeActive_;
    QByteArray text;
    if (fromLarge) {
        // JS-06: the large view's text, read whole (formatted, it goes to the code editor).
        const plumacode::ByteBuffer& buffer = large_->buffer();
        if (large_->isReadOnly()) return;
        if (large_->isModified() && !largeFromEditor_ && !largeDirty_) {
            infoBar_->showMessage(tr("Save the file first: formatting it here cannot be undone past its changes."),
                                  {{tr("OK"), nullptr}});
            return;
        }
        const qint64 memory = plumacode::physicalMemory();
        if ((memory > 0 && buffer.size() > memory / 4) || buffer.size() > (qint64(1) << 31) - 1) {
            infoBar_->showMessage(tr("This file is too large to format here."), {{tr("OK"), nullptr}});
            return;
        }
        text = buffer.bytes();
    } else {
        const QByteArrayView view = editor_->text();
        text = QByteArray(view.data(), view.size());
    }
    plumacode::json::FormatOptions options;
    options.minify = minify;
    options.indent = editor_->indentUnit();

    auto job = std::make_shared<LoadJob>();
    job->total = std::max<qint64>(1, text.size());
    reformat_ = job;
    setReadOnly(true);
    progress_->setValue(0);
    progress_->show();
    auto* timer = new QTimer(this);
    timer->setInterval(50);
    connect(timer, &QTimer::timeout, this, [this, job, timer] {
        if (reformat_ != job) {
            timer->deleteLater();
            return;
        }
        progress_->setValue(int(1000 * job->consumed / job->total));
    });
    timer->start();
    infoBar_->showMessage(minify ? tr("Minifying the JSON…") : tr("Formatting the JSON…"),
                          {{tr("Cancel"), [this] { cancelReformat(); }}});

    QThreadPool::globalInstance()->start([job, text = std::move(text), options, minify, fromLarge,
                                          self = QPointer<DocumentTab>(this)] {
        plumacode::json::FormatResult result = plumacode::json::format(text, options, [&job](qsizetype read) {
            job->consumed = read;
            return !job->cancelled.load();
        });
        if (job->cancelled.load()) return;
        const qint64 longest = result.text ? longestLine(*result.text) : 0;
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, job, result = std::move(result), minify, fromLarge, longest] {
            if (!self || self->reformat_ != job) return;
            self->reformat_.reset();
            self->progress_->hide();
            self->setReadOnly(false);
            self->infoBar_->dismiss();
            self->reformatDone(minify, fromLarge, result.text, result.error, longest);
        }, Qt::QueuedConnection);
    });
}

void DocumentTab::reformatDone(bool minify, bool fromLarge, const std::optional<QByteArray>& text, const QString& error,
                               qint64 longest) {
    if (!text) {
        infoBar_->showMessage((minify ? tr("The JSON was not minified: %1") : tr("The JSON was not formatted: %1")).arg(error),
                              {{tr("OK"), nullptr}});
        return;
    }
    if (fromLarge != largeActive_) return;  // the document went to the other view meanwhile
    const bool longLines = longest >= jsonLongLineBytes && path_ != keepInEditorPath_;
    if (!fromLarge) {
        if (editor_->text() == QByteArrayView(*text)) return;
        if (longLines) {
            // JS-06: a line too long for the code editor (minified, say): shown in the large file
            // view; the code editor keeps the text it had, and undo goes back to it.
            largeFromEditor_ = true;
            showBytesInLarge(*text, [this] { backFromLarge(); });
            noticeLongLine(longest);
            return;
        }
        editor_->send(SCI_BEGINUNDOACTION);
        editor_->send(SCI_SETTARGETRANGE, 0, editor_->send(SCI_GETLENGTH));
        editor_->send(SCI_REPLACETARGET, text->size(), reinterpret_cast<sptr_t>(text->constData()));
        editor_->send(SCI_ENDUNDOACTION);
        editor_->send(SCI_GOTOPOS, 0);
        return;
    }
    if (large_->buffer().bytes() == *text) return;
    if (longLines) {
        // Still too long for the code editor: in the large view again; undo shows what it had.
        std::function<void()> undo;
        if (largeFromEditor_) {
            undo = [this] { backFromLarge(); };
        } else {
            const bool memory = !large_->buffer().isFileBacked();
            const QByteArray before = memory ? large_->buffer().bytes() : QByteArray();
            const bool dirty = largeDirty_;
            undo = [this, memory, before, dirty] {
                if (memory) {
                    showBytesInLarge(before, {});
                    largeDirty_ = dirty || savedSinceSwitch_;
                } else {
                    const bool saved = savedSinceSwitch_;
                    loadInLargeView(path_);
                    largeDirty_ = saved;  // the file has the text saved since
                }
                emit modifiedChanged();
            };
        }
        showBytesInLarge(*text, std::move(undo));
        return;
    }
    // Formatted: to the code editor, where everything else works; the large view stays behind
    // it, and undo at the start of the editor's history goes back to it.
    if (largeFromEditor_) {
        // The editor still has the text before the large view: the new one in one undo step.
        backFromLarge();
        editor_->send(SCI_BEGINUNDOACTION);
        editor_->send(SCI_SETTARGETRANGE, 0, editor_->send(SCI_GETLENGTH));
        editor_->send(SCI_REPLACETARGET, text->size(), reinterpret_cast<sptr_t>(text->constData()));
        editor_->send(SCI_ENDUNDOACTION);
        editor_->send(SCI_GOTOPOS, 0);
        return;
    }
    const bool hadFocus = large_->isAncestorOf(QApplication::focusWidget());
    leaveLarge(false);
    editor_->setContent(*text);
    largeBehind_ = true;
    savedSinceSwitch_ = false;
    viewDirty_ = true;  // not what the file has
    if (hadFocus) editor_->setFocus();
    emit documentReplaced();
    emit modifiedChanged();
    emit contentChanged();
}

bool DocumentTab::undoIntoLarge() {
    if (primary_) return primary_->undoIntoLarge();
    if (!largeBehind_ || largeActive_ || editor_->send(SCI_CANUNDO)) return false;
    largeBehind_ = false;
    const bool saved = savedSinceSwitch_;
    editor_->setContent({});
    viewDirty_ = false;
    showLarge();
    largeDirty_ = largeDirty_ || saved;  // the file has the editor's text, saved since
    savedSinceSwitch_ = false;
    emit documentReplaced();
    emit modifiedChanged();
    emit contentChanged();
    return true;
}

void DocumentTab::backFromLarge() {
    const bool saved = savedSinceSwitch_;
    leaveLarge();
    largeFromEditor_ = false;
    largeDirty_ = false;
    savedSinceSwitch_ = false;
    viewDirty_ = viewDirty_ || saved;  // the file has the large view's text, saved since
    emit documentReplaced();
    emit modifiedChanged();
    emit contentChanged();
}

void DocumentTab::showBytesInLarge(const QByteArray& bytes, std::function<void()> undo) {
    ensureLarge();
    large_->openBytes(bytes, path_);
    large_->setUndoBefore(std::move(undo));
    largeDirty_ = true;
    savedSinceSwitch_ = false;
    showLarge();
    emit documentReplaced();
    emit modifiedChanged();
    emit contentChanged();
}

void DocumentTab::noticeLongLine(qint64 longest) {
    QList<InfoBar::Action> actions;
    if (language().lexer && std::strcmp(language().lexer, "json") == 0)
        actions.append({tr("Format JSON"), [this] { reformatJson(false); }});
    if (!largeFromEditor_ && !path_.isEmpty() && !isModified())
        actions.append({tr("Open in the Code Editor"), [this] { openInCodeEditor(); }});
    actions.append({tr("OK"), nullptr});
    infoBar_->showMessage(tr("This text has a line of %1 MB, too long for the code editor: it is shown in the large file view, "
                             "where typing in it is fast.")
                              .arg(double(longest) / (1024 * 1024), 0, 'f', 1),
                          actions);
}

QString DocumentTab::viewSwitchBlocked() const {
    const DocumentTab* d = document();
    if (d->markdownActive_ || d->hexActive_ || d->imageActive_) return tr("Only text documents change view.");
    if (isLoading() || d->saving_ || d->waiting_ || d->reformat_) return tr("Wait until the document has loaded or saved.");
    if (plumacode::paths::isRemote(d->path_)) return tr("The large file view opens files of this computer only.");
    if (!d->largeActive_ && d->format_.encoding != Encoding::Utf8 && d->format_.encoding != Encoding::Utf8Bom)
        return tr("The large file view shows UTF-8 text only; this document is %1.")
            .arg(QLatin1StringView(plumacode::encodingName(d->format_.encoding)));
    if (!d->views().isEmpty() || primary_) return tr("Close the other views of this document first.");
    return {};
}

qint64 DocumentTab::longLineForEditor() const {
    const DocumentTab* d = document();
    if (!d->largeActive_) return 0;
    qint64 longest = 0;
    if (d->largeFromEditor_ && d->editor_->text() == QByteArrayView(d->large_->buffer().bytes())) return 0;  // the editor's own text comes back
    if (d->large_->isModified() || d->largeDirty_ || !d->large_->buffer().isFileBacked()) {
        const plumacode::ByteBuffer& buffer = d->large_->buffer();
        if (buffer.size() > (qint64(1) << 31) - 1) return buffer.size();
        longest = longestLine(buffer.bytes());
    } else {
        longest = longestLineOf(d->path_);
    }
    return longest >= jsonLongLineBytes ? longest : 0;
}

bool DocumentTab::showInLargeView(QString* error) {
    if (primary_) return primary_->showInLargeView(error);
    if (largeActive_) return true;
    if (const QString why = viewSwitchBlocked(); !why.isEmpty()) {
        if (error) *error = why;
        return false;
    }
    const qint64 anchor = editor_->send(SCI_GETANCHOR);
    const qint64 caret = editor_->send(SCI_GETCURRENTPOS);
    const bool bom = format_.encoding == Encoding::Utf8Bom;
    if (!isModified() && !path_.isEmpty()) {
        // The file as it is on the disk, read as it is shown.
        const LoadResult result = loadInLargeView(path_, error);
        if (result != LoadResult::Ok) return false;
        large_->setSelection(anchor + (bom ? 3 : 0), caret + (bom ? 3 : 0));
        return true;
    }
    // Unsaved: the editor's text, kept in memory; undo at its start comes back here.
    const QByteArrayView text = editor_->text();
    largeFromEditor_ = true;
    showBytesInLarge(QByteArray(text.data(), text.size()), [this] { backFromLarge(); });
    large_->setSelection(anchor, caret);
    return true;
}

bool DocumentTab::showInCodeEditor(QString* error) {
    if (primary_) return primary_->showInCodeEditor(error);
    if (!largeActive_) return true;
    if (const QString why = viewSwitchBlocked(); !why.isEmpty()) {
        if (error) *error = why;
        return false;
    }
    const qint64 anchor = large_->anchor();
    const qint64 caret = large_->caret();
    auto place = [this, anchor, caret](qint64 shift) {
        const qint64 length = editor_->send(SCI_GETLENGTH);
        editor_->send(SCI_SETSEL, std::clamp<qint64>(anchor - shift, 0, length), std::clamp<qint64>(caret - shift, 0, length));
        editor_->send(SCI_SCROLLCARET);
    };
    if (largeFromEditor_) {
        // It came from the editor: the editor's text and history back, with the changes made
        // here as one more undo step.
        // (Saved meanwhile, its buffer is not "modified", but still not the editor's text.)
        const QByteArray text = large_->buffer().bytes();
        const bool changed = editor_->text() != QByteArrayView(text);
        backFromLarge();
        if (changed) {
            editor_->send(SCI_BEGINUNDOACTION);
            editor_->send(SCI_SETTARGETRANGE, 0, editor_->send(SCI_GETLENGTH));
            editor_->send(SCI_REPLACETARGET, text.size(), reinterpret_cast<sptr_t>(text.constData()));
            editor_->send(SCI_ENDUNDOACTION);
        }
        place(0);
        return true;
    }
    if (!large_->isModified() && !largeDirty_ && large_->buffer().isFileBacked() && !path_.isEmpty()) {
        // The file, unchanged: read again in the code editor, long lines and all.
        const LoadResult result = openInCodeEditor(error);
        if (result == LoadResult::Ok) {
            place(format_.encoding == Encoding::Utf8Bom ? 3 : 0);
        } else if (result == LoadResult::Loading) {
            auto once = std::make_shared<QMetaObject::Connection>();
            *once = connect(this, &DocumentTab::loadFinished, this, [this, once, place](bool ok) {
                disconnect(*once);
                if (ok) place(format_.encoding == Encoding::Utf8Bom ? 3 : 0);
            });
        } else {
            return false;
        }
        return true;
    }
    // Unsaved text, or text only in memory: to the editor; the large view stays behind it, and
    // undo at the start of the editor's history goes back to it.
    const plumacode::ByteBuffer& buffer = large_->buffer();
    const qint64 memory = plumacode::physicalMemory();
    if ((memory > 0 && buffer.size() > memory / 4) || buffer.size() > (qint64(1) << 31) - 1) {
        if (error) *error = tr("This text is too large for the code editor.");
        return false;
    }
    const QByteArray text = buffer.bytes();
    const bool hadFocus = large_->isAncestorOf(QApplication::focusWidget());
    leaveLarge(false);
    editor_->setContent(text);
    largeBehind_ = true;
    savedSinceSwitch_ = false;
    viewDirty_ = true;  // not what the file has
    if (hadFocus) editor_->setFocus();
    place(0);
    emit documentReplaced();
    emit modifiedChanged();
    emit contentChanged();
    return true;
}

DocumentTab::LoadResult DocumentTab::openInCodeEditor(QString* error) {
    if (primary_) return primary_->openInCodeEditor(error);
    keepInEditorPath_ = path_;
    return load(path_, error);
}

void DocumentTab::dropLargeHistory() {
    largeFromEditor_ = largeDirty_ = largeBehind_ = savedSinceSwitch_ = false;
    if (large_ && !largeActive_) large_->close();
}

void DocumentTab::cancelReformat() {
    if (primary_) {
        primary_->cancelReformat();
        return;
    }
    if (!reformat_) return;
    reformat_->cancelled = true;
    reformat_.reset();
    progress_->hide();
    setReadOnly(false);
    infoBar_->dismiss();
}

void DocumentTab::applyMarkdownAppearance() {
    if (!markdown_) return;
    // The editor zoom scales the Markdown fonts too (U-04).
    plumacode::Theme theme = theme_;
    theme.markdown.fontSize = std::max(6.0, theme.markdown.fontSize + zoom_);
    theme.markdown.monoFontSize = std::max(6.0, theme.markdown.monoFontSize + zoom_);
    // MD-18: the other appearance's colours (and those of the code in it); the fonts stay.
    if (markdownDark_ && *markdownDark_ != plumacode::markdownIsDark(theme)) {
        const plumacode::Theme& other = plumacode::Theme::builtin(*markdownDark_);
        theme.markdown.colors = other.markdown.colors;
        theme.syntax = other.syntax;
        theme.dark = *markdownDark_;
    }
    markdown_->setTheme(theme);
    markdown_->setAttachmentsFolder(settings_.markdown.attachmentsFolder);  // MD-10
    markdown_->setTablesWrapByDefault(settings_.markdown.wrapTables);      // TB-09
    markdown_->setMath(settings_.mathEvaluate, settings_.mathDecimalComma ? plumacode::math::Decimal::Comma : plumacode::math::Decimal::Point);  // MA-02
    // MD-07: remote images load without asking only when the settings say so.
    if (settings_.markdown.remoteImagesAlways) markdown_->mdLayout()->setRemoteImagesAllowed(true);
}

void DocumentTab::setMarkdownDark(std::optional<bool> dark) {
    if (markdownDark_ == dark) return;
    markdownDark_ = dark;
    applyMarkdownAppearance();
}

bool DocumentTab::markdownIsDark() const {
    return markdownDark_.value_or(plumacode::markdownIsDark(theme_));
}

void DocumentTab::setWordWrap(bool on) {
    editor_->setWordWrap(on);
}

bool DocumentTab::wordWrap() const {
    return editor_->wordWrap();
}

void DocumentTab::setZoom(int zoom) {
    zoom_ = zoom;
    editor_->setZoom(zoom);
    applyMarkdownAppearance();
    applyHexAppearance();
    applyLargeAppearance();
}

qint64 DocumentTab::backgroundLoadThreshold() {
    return backgroundThreshold;
}

void DocumentTab::setBackgroundLoadThreshold(qint64 bytes) {
    backgroundThreshold = bytes;
}

double DocumentTab::loadProgress() const {
    if (primary_) return primary_->loadProgress();
    return job_ ? double(job_->consumed.load()) / double(std::max<qint64>(1, job_->total.load())) : 0.0;
}

DocumentTab::LoadResult DocumentTab::load(const QString& path, QString* error, bool allowBinary,
                                          std::optional<Encoding> encoding) {
    if (primary_) return primary_->load(path, error, allowBinary, encoding);
    if (plumacode::paths::isRemote(path)) return loadRemote(plumacode::paths::absolute(path), allowBinary, encoding);
    QString message;
    auto fail = [&](LoadResult result) {
        if (error) *error = message;
        return result;
    };
    const DiskStamp stamp = localStamp(path);  // before reading: a later change is noticed
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        message = file.errorString();
        return fail(LoadResult::Error);
    }
    const bool binary = !encoding && plumacode::looksBinary(file.peek(kBinaryProbeBytes));
    if (binary && !allowBinary) {
        // HX-02: a binary file opens in the hex editor.
        file.close();
        const LoadResult result = loadHex(QFileInfo(path).absoluteFilePath(), std::nullopt, stamp, message);
        return result == LoadResult::Ok ? result : fail(result);
    }

    plumacode::DecodeOptions options;
    options.encoding = encoding;
    options.verbatim = binary;  // a binary opened anyway is kept byte for byte
    const QString absolute = QFileInfo(path).absoluteFilePath();
    const std::optional<ViewState> view = viewFor(absolute);

    // MD-06: Markdown files open in the live preview, read here at once (they are small).
    if (!binary && isMarkdownLanguage(LanguageRegistry::forPath(absolute)) && wantsMarkdownView(file.size())) {
        const QByteArray bytes = file.readAll();
        if (file.error() != QFileDevice::NoError) {
            message = file.errorString();
            return fail(LoadResult::Error);
        }
        const LoadResult result = loadMarkdown(absolute, bytes, encoding, stamp, view, message);
        return result == LoadResult::Ok ? result : fail(result);
    }
    // JS-06: a line too long for the code editor: in the large file view, unless asked for here.
    if (!binary && !encoding && absolute != keepInEditorPath_ && file.size() >= jsonLongLineBytes &&
        file.size() <= kLongLineScanLimit && views().isEmpty() && startsAsUtf8(file.peek(64 * 1024))) {
        const qint64 longest = longestLineOf(absolute);
        if (longest >= jsonLongLineBytes) {
            file.close();
            if (loadInLargeView(absolute) == LoadResult::Ok) {
                noticeLongLine(longest);
                return LoadResult::Ok;
            }
            if (!file.open(QIODevice::ReadOnly)) {
                message = file.errorString();
                return fail(LoadResult::Error);
            }
        }
    }
    cancelLoad();
    forcedEncoding_ = encoding;
    verbatim_ = binary;
    Scintilla::ILoader* loader = editor_->createLoader(file.size());

    if (file.size() < backgroundThreshold) {
        const std::optional<plumacode::TextFormat> format =
            decodeInto(file, loader, options, [](qsizetype) { return true; }, message);
        if (!format) {
            loader->Release();
            return fail(encoding ? LoadResult::InvalidEncoding : LoadResult::Error);
        }
        finishLoad(absolute, *format, loader->ConvertToDocument(), stamp, view);
        return LoadResult::Ok;
    }

    // F-04: large files are read and converted on another thread. The editor shows what it
    // had (empty for a new tab) and is read-only until the new document is swapped in.
    file.close();
    const std::shared_ptr<LoadJob> job = beginLoading(absolute, std::max<qint64>(1, QFileInfo(path).size()));
    decodeInBackground(job, loader, absolute, stamp, view,
                       [absolute, options](Scintilla::ILoader* loader, const std::function<bool(qsizetype)>& keepGoing,
                                           QString& message) -> std::optional<plumacode::TextFormat> {
                           QFile file(absolute);
                           if (!file.open(QIODevice::ReadOnly)) {
                               message = file.errorString();
                               return std::nullopt;
                           }
                           return decodeInto(file, loader, options, keepGoing, message);
                       });
    return LoadResult::Loading;
}

// R-14: a file on a server is downloaded (with progress, the editor read-only meanwhile) and
// then decoded as a local one. Nothing waits for the network: the result comes with
// loadFinished(). A file that is not there starts a new document.
DocumentTab::LoadResult DocumentTab::loadRemote(const QString& absolute, bool allowBinary, std::optional<Encoding> encoding) {
    const std::optional<ViewState> view = viewFor(absolute);
    cancelLoad();
    const std::shared_ptr<LoadJob> job = beginLoading(absolute, 1);
    job->done.release();  // no worker yet
    // HX-21: its first bytes, and its size: a small file is all here already; a large binary
    // one opens in the hex editor, read as it is shown; any other is read whole.
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(absolute);
    fs->readRange(absolute, 0, plumacode::ByteBuffer::kServerBlock, this,
                  [this, fs, job, absolute, allowBinary, encoding, view](QByteArray first, plumacode::FileInfo info, plumacode::FileResult result) {
        if (job_ != job) return;
        if (!result.ok()) {
            remoteReadFailed(result, absolute, allowBinary, encoding);
            return;
        }
        if (first.size() >= info.size) {
            remoteBytesRead(job, absolute, allowBinary, encoding, view, std::move(first), info);
            return;
        }
        const bool binary = !encoding && plumacode::looksBinary(QByteArrayView(first).first(std::min(first.size(), kBinaryProbeBytes)));
        if (binary && !allowBinary && info.size > serverHexLimit()) {
            endLoading();
            QString message;
            const LoadResult loaded = loadServerHex(absolute, info, std::move(first), message);
            emit loadFinished(loaded == LoadResult::Ok, message);
            return;
        }
        fs->readFile(
            absolute, this,
            [this, job](qint64 received, qint64 total) {
                if (job_ != job) return;
                job->total = std::max<qint64>(1, total);
                job->consumed = received;
            },
            [this, job, absolute, allowBinary, encoding, view](QByteArray bytes, plumacode::FileInfo info, plumacode::FileResult result) {
                if (job_ != job) return;  // cancelled, or another load since
                if (!result.ok()) remoteReadFailed(result, absolute, allowBinary, encoding);
                else remoteBytesRead(job, absolute, allowBinary, encoding, view, std::move(bytes), info);
            });
    });
    return LoadResult::Loading;
}

void DocumentTab::remoteReadFailed(const plumacode::FileResult& result, const QString& absolute, bool allowBinary,
                                   std::optional<Encoding> encoding) {
    endLoading();
    if (result.code == plumacode::FileResult::NotFound) {
        startNew(absolute);
        emit loadFinished(true, {});
    } else if (result.code == plumacode::FileResult::Disconnected) {
        waitForServer(absolute, allowBinary, encoding);
        emit loadFinished(true, {});
    } else {
        emit loadFinished(false, result.message);
    }
}

void DocumentTab::remoteBytesRead(const std::shared_ptr<LoadJob>& job, const QString& absolute, bool allowBinary,
                                  std::optional<Encoding> encoding, const std::optional<ViewState>& view, QByteArray bytes,
                                  const plumacode::FileInfo& info) {
    const bool binary = !encoding && plumacode::looksBinary(QByteArrayView(bytes).first(std::min(bytes.size(), kBinaryProbeBytes)));
    QString message;
    if (binary && !allowBinary) {
        endLoading();
        const LoadResult loaded = loadHex(absolute, std::move(bytes), info, message);
        emit loadFinished(loaded == LoadResult::Ok, message);
        return;
    }
    if (!binary && isMarkdownLanguage(LanguageRegistry::forPath(absolute)) && wantsMarkdownView(bytes.size())) {
        endLoading();
        const LoadResult loaded = loadMarkdown(absolute, bytes, encoding, info, view, message);
        emit loadFinished(loaded == LoadResult::Ok, message);
        return;
    }
    plumacode::DecodeOptions options;
    options.encoding = encoding;
    options.verbatim = binary;
    forcedEncoding_ = encoding;
    verbatim_ = binary;
    Scintilla::ILoader* loader = editor_->createLoader(bytes.size());
    if (bytes.size() < backgroundThreshold) {
        const std::optional<plumacode::TextFormat> format = decodeBytes(bytes, loader, options, [](qsizetype) { return true; }, message);
        endLoading();
        if (!format) {
            loader->Release();
            emit loadFinished(false, message);
            return;
        }
        finishLoad(absolute, *format, loader->ConvertToDocument(), info, view);
        emit loadFinished(true, {});
        return;
    }
    job->done.acquire();  // the worker has the loader from here on
    job->total = std::max<qint64>(1, bytes.size());
    job->consumed = 0;
    decodeInBackground(job, loader, absolute, info, view,
                       [bytes, options](Scintilla::ILoader* loader, const std::function<bool(qsizetype)>& keepGoing, QString& message) {
                           return decodeBytes(bytes, loader, options, keepGoing, message);
                       });
}

// R-16, R-21: a file of a server that cannot be reached now (a restored session, a dropped
// connection) waits in its tab, empty and read-only, and loads when the connection is back.
void DocumentTab::waitForServer(const QString& absolute, bool allowBinary, std::optional<Encoding> encoding) {
    const std::optional<plumacode::remote::RemotePath> remote = plumacode::remote::parse(absolute);
    if (!remote) return;
    plumacode::remote::Connection* connection = plumacode::remote::Connection::to(remote->destination);
    startNew(absolute);
    waiting_ = true;
    setReadOnly(true);
    infoBar_->showMessage(tr("Cannot reach %1: %2 opens when the connection is back.")
                              .arg(remote->destination, plumacode::paths::fileName(absolute)),
                          {{tr("Reconnect"), [connection] { connection->open(); }}});
    connect(connection, &plumacode::remote::Connection::connected, this, [this, absolute, allowBinary, encoding] {
        if (!waiting_ || path_ != absolute) return;
        waiting_ = false;
        setReadOnly(false);
        infoBar_->dismiss();
        load(absolute, nullptr, allowBinary, encoding);
    }, Qt::SingleShotConnection);
}

std::optional<DocumentTab::ViewState> DocumentTab::viewFor(const QString& absolute) const {
    if (absolute != path_ || isUntitled()) return std::nullopt;
    return ViewState{qint64(caretLine() - 1), markdownActive_ ? 0 : qint64(editor_->send(SCI_GETFIRSTVISIBLELINE))};
}

DocumentTab::LoadResult DocumentTab::loadMarkdown(const QString& absolute, const QByteArray& bytes,
                                                  std::optional<Encoding> encoding, const DiskStamp& stamp,
                                                  std::optional<ViewState> view, QString& message) {
    std::optional<plumacode::DecodedText> decoded;
    if (encoding) decoded = plumacode::decodeTextAs(bytes, *encoding);
    else decoded = plumacode::decodeText(bytes);
    if (!decoded) {
        message = notValidIn(*encoding);
        return LoadResult::InvalidEncoding;
    }
    cancelLoad();
    forcedEncoding_ = encoding;
    verbatim_ = false;
    const bool samePath = absolute == path_;
    const bool source = samePath && markdownActive_ ? markdown_->sourceMode() : settings_.markdown.sourceByDefault;
    path_ = absolute;
    format_ = decoded->format;
    stamp_ = stamp;
    recovered_ = false;
    missing_ = false;
    viewDirty_ = false;
    saveFailed_ = false;
    editor_->setLanguage(LanguageRegistry::forPath(absolute));
    showMarkdown(decoded->text);
    markdown_->setSourceMode(source);
    if (view) markdownTarget_->goToLine(view->caretLine + 1, 1);
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
    return LoadResult::Ok;
}

std::shared_ptr<DocumentTab::LoadJob> DocumentTab::beginLoading(const QString& absolute, qint64 total) {
    auto job = std::make_shared<LoadJob>();
    job->total = total;
    job_ = job;
    loadingPath_ = absolute;
    setReadOnly(true);
    progress_->setValue(0);
    progress_->show();
    if (!progressTimer_) {
        progressTimer_ = new QTimer(this);
        progressTimer_->setInterval(50);
        connect(progressTimer_, &QTimer::timeout, this, [this] { progress_->setValue(int(loadProgress() * 1000)); });
    }
    progressTimer_->start();
    return job;
}

void DocumentTab::endLoading() {
    job_.reset();
    loadingPath_.clear();
    if (progressTimer_) progressTimer_->stop();
    progress_->hide();
    setReadOnly(false);
}

void DocumentTab::decodeInBackground(const std::shared_ptr<LoadJob>& job, Scintilla::ILoader* loader,
                                     const QString& absolute, const DiskStamp& stamp, std::optional<ViewState> view,
                                     Decode decode) {
    QThreadPool::globalInstance()->start([job, loader, decode = std::move(decode), absolute, stamp, view,
                                          self = QPointer<DocumentTab>(this)] {
        QString message;
        void* document = nullptr;
        const std::optional<plumacode::TextFormat> format = decode(loader, [&job](qsizetype consumed) {
            job->consumed = consumed;
            return !job->cancelled.load();
        }, message);
        const bool cancelled = job->cancelled.load();
        if (format && !cancelled)
            document = loader->ConvertToDocument();
        else
            loader->Release();
        job->done.release();  // the tab may be destroyed from here on
        if (cancelled) return;
        // `self` is only dereferenced on the GUI thread.
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, job, document, format, message, absolute, stamp, view] {
            if (!self || self->job_ != job) {
                releaseDocument(document);
                return;
            }
            self->endLoading();
            if (!format) {
                emit self->loadFinished(false, message.isEmpty() ? tr("The file could not be read.") : message);
                return;
            }
            self->finishLoad(absolute, *format, document, stamp, view);
            emit self->loadFinished(true, {});
        }, Qt::QueuedConnection);
    });
}

DocumentTab::LoadResult DocumentTab::reload(QString* error) {
    if (primary_) return primary_->reload(error);
    if (isUntitled()) return LoadResult::Error;
    if (largeActive_) return loadInLargeView(path_, error);
    if (hexActive_) {
        // In the hex editor again, whatever the file is.
        if (plumacode::paths::isRemote(path_)) {
            reloadRemoteHex(path_);  // HX-21: a large one read as shown again
            return LoadResult::Loading;
        }
        QString message;
        const LoadResult result = loadHex(path_, std::nullopt, localStamp(path_), message);
        if (error) *error = message;
        return result;
    }
    return load(path_, error, verbatim_, forcedEncoding_);
}

void DocumentTab::cancelLoad() {
    if (!job_) return;
    std::shared_ptr<LoadJob> job = std::move(job_);
    loadingPath_.clear();
    job->cancelled = true;
    // Wait for the worker to let go of the loader; it stops within one piece (1 MB).
    job->done.acquire();
    if (progressTimer_) progressTimer_->stop();
    progress_->hide();
    setReadOnly(false);
}

void DocumentTab::finishLoad(const QString& path, const plumacode::TextFormat& format, void* document,
                             const DiskStamp& stamp, std::optional<ViewState> view) {
    const bool samePath = path == path_;
    const bool image = wantsImage(path, samePath);
    path_ = path;
    format_ = format;
    stamp_ = stamp;
    recovered_ = false;
    missing_ = false;
    viewDirty_ = false;
    saveFailed_ = false;
    if (markdownActive_) showCode({});
    if (hexActive_) leaveHex();
    if (largeActive_) leaveLarge();
    dropLargeHistory();
    editor_->adoptDocument(document);
    emit documentReplaced();
    if (isMarkdownLanguage(LanguageRegistry::forPath(path_)) && !wantsMarkdownView(stamp.size))
        noticeLargeMarkdown(stamp.size);
    if (!samePath) {
        // A reload keeps the language and indentation the user may have chosen.
        setLanguage(LanguageRegistry::forFile(path_, firstLine()));
        applyIndentation(detectIndentation_);
    }

    if (view) {
        const auto line = std::min<qint64>(view->caretLine, editor_->send(SCI_GETLINECOUNT) - 1);
        editor_->send(SCI_GOTOLINE, line);
        editor_->send(SCI_SETFIRSTVISIBLELINE, view->firstVisibleLine);
    }
    setFormatDirty(false);
    endImageLoad(image);
    emit formatChanged();
    emit modifiedChanged();
}

void DocumentTab::startNewHex(const QByteArray& bytes) {
    startNew();
    showHex(plumacode::ByteBuffer());
    hex_->view()->replaceRange(0, 0, bytes, false);
    hex_->view()->setCaret(0);
    emit formatChanged();  // the window's hex commands
}

void DocumentTab::startNew(const QString& path) {
    if (primary_) return primary_->startNew(path);
    cancelLoad();
    if (waiting_) {
        waiting_ = false;
        setReadOnly(false);
    }
    path_ = plumacode::paths::absolute(path);
    format_ = {};
    forcedEncoding_.reset();
    verbatim_ = false;
    recovered_ = false;
    missing_ = false;
    stamp_ = {};
    viewDirty_ = false;
    if (markdownActive_) showCode({});
    if (hexActive_) leaveHex();
    if (largeActive_) leaveLarge();
    dropLargeHistory();
    leaveImage();
    editor_->setContent({});
    applyIndentation(false);
    setLanguage(path_.isEmpty() ? LanguageRegistry::plainText() : LanguageRegistry::forPath(path_));
    if (isMarkdownLanguage(language())) showMarkdown({});  // `plumacode new.md`
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
}

void DocumentTab::restore(const QString& path, const plumacode::TextFormat& format, const QString& language,
                          const QByteArray& utf8, const DiskStamp& stamp, bool hex) {
    if (primary_) return primary_->restore(path, format, language, utf8, stamp, hex);
    cancelLoad();
    path_ = path;
    format_ = format;
    forcedEncoding_.reset();
    verbatim_ = false;
    stamp_ = stamp;
    missing_ = false;
    viewDirty_ = false;
    if (markdownActive_) showCode({});
    if (hexActive_) leaveHex();
    if (hex) {
        // HX-10: unsaved bytes come back in the hex editor.
        editor_->setContent({});
        setLanguage(path_.isEmpty() ? LanguageRegistry::plainText() : LanguageRegistry::forPath(path_));
        showHex(plumacode::ByteBuffer(utf8));
        recovered_ = true;
        endImageLoad(wantsImage(path_, false));
        emit formatChanged();
        emit modifiedChanged();
        return;
    }
    const qsizetype firstEnd = utf8.indexOf('\n');
    Language chosen = LanguageRegistry::forFile(path_, QByteArrayView(utf8).first(firstEnd < 0 ? utf8.size() : firstEnd));
    for (const Language& l : LanguageRegistry::all())
        if (l.name == language) chosen = l;
    const qint64 longest = longestLine(utf8);
    if (longest >= jsonLongLineBytes && path_ != keepInEditorPath_) {
        // JS-06: a line too long for the code editor (a minified text, unsaved): back in the
        // large file view, as unsaved changes.
        editor_->setContent({});
        setLanguage(chosen);
        showBytesInLarge(utf8, {});
        recovered_ = true;
        noticeLongLine(longest);
        emit formatChanged();
        return;
    }
    if (largeActive_) leaveLarge();
    dropLargeHistory();
    editor_->setContent(utf8);
    setLanguage(chosen);
    applyIndentation(detectIndentation_);
    if (isMarkdownLanguage(chosen) && wantsMarkdownView(utf8.size())) showMarkdown(QString::fromUtf8(utf8));
    recovered_ = true;
    endImageLoad(wantsImage(path_, false));
    emit formatChanged();
    emit modifiedChanged();
}

DocumentTab::History DocumentTab::history() const {
    if (primary_) return primary_->history();
    History h;
    if (hexActive_ || markdownActive_ || isLoading()) return h;
    // The editor's save point is the file's only when its text was read from it or saved.
    const bool editorSaved = !recovered_ && !viewDirty_ && !missing_;
    h.editorSaved = editorSaved;
    if (largeActive_) {
        if (largeFromEditor_) {
            // Undo at the start of the large view goes back to the code editor's text.
            h.behind = History::Behind::Editor;
            h.behindText = editor_->content();
            h.behindUndo = editor_->undoHistory(kHistoryLimit, editorSaved).value_or(QByteArray());
        }
        return h;
    }
    h.undo = editor_->undoHistory(kHistoryLimit, editorSaved).value_or(QByteArray());
    if (largeBehind_ && large_) {
        // Undo at the start of the editor's history goes back to the large view's text.
        if (large_->buffer().isFileBacked()) {
            if (!largeDirty_) h.behind = History::Behind::LargeFile;
        } else if (large_->buffer().size() <= kHistoryLimit) {
            h.behind = History::Behind::LargeInMemory;
            h.behindText = large_->buffer().bytes();
        }
    }
    return h;
}

void DocumentTab::restoreHistory(const History& history, const DiskStamp& stamp) {
    if (primary_) return primary_->restoreHistory(history, stamp);
    if (history.isEmpty() || hexActive_ || markdownActive_ || isLoading()) return;
    // The file as it was when the history was taken (or none, untitled).
    const bool sameFile = isUntitled() || (stamp_ == stamp && checkDisk() == DiskState::Unchanged);
    if (largeActive_) {
        if (history.behind != History::Behind::Editor || !(recovered_ || largeDirty_ || sameFile)) return;
        editor_->setContent(history.behindText);
        const bool restored = !history.behindUndo.isEmpty() && editor_->restoreUndoHistory(history.behindUndo, sameFile);
        // Its save point is the file's: with no history, its text is.
        const bool saved = sameFile && history.editorSaved && (!restored || editor_->send(SCI_GETUNDOSAVEPOINT) >= 0);
        // Back in the code editor, modified only if its text is not the file's (the large view's
        // own changes keep the tab modified meanwhile).
        viewDirty_ = !saved;
        recovered_ = false;
        largeFromEditor_ = true;
        large_->setUndoBefore([this] { backFromLarge(); });
        return;
    }
    // A text read from the file again gets its history only if the file is the same; a
    // restored one always (it is the text the history was taken with), without the save point
    // if the file changed.
    if (!recovered_ && !sameFile) return;
    if (!history.undo.isEmpty() && editor_->restoreUndoHistory(history.undo, sameFile) && recovered_ &&
        editor_->send(SCI_GETUNDOSAVEPOINT) >= 0)
        recovered_ = false;  // the history reaches the file's text: modified as Scintilla says
    switch (history.behind) {
    case History::Behind::LargeInMemory:
        ensureLarge();
        large_->openBytes(history.behindText, path_);
        largeBehind_ = true;
        largeDirty_ = true;
        break;
    case History::Behind::LargeFile:
        if (!sameFile || path_.isEmpty()) break;
        ensureLarge();
        if (large_->open(path_)) {
            largeBehind_ = true;
            largeDirty_ = false;
        }
        break;
    default:
        break;
    }
    emit modifiedChanged();
}

DocumentTab::SaveResult DocumentTab::save(const QString& path, QString* error, bool overwrite) {
    if (primary_) return primary_->save(path, error, overwrite);
    // Not while JSON is formatted or minified: its result replaces the text, perhaps while the
    // blocks are being written (the save lets events through), and the file would be half of each.
    if (isLoading() || saving_ || waiting_ || reformat_) {
        if (error)
            *error = saving_      ? tr("The file is being saved.")
                     : reformat_ ? tr("The JSON is still being formatted; save when it is done, or cancel it.")
                                 : tr("The file is still loading.");
        return SaveResult::Busy;
    }
    QByteArray bytes;
    if (largeActive_ && plumacode::paths::isRemote(plumacode::paths::absolute(path))) {
        if (error) *error = tr("A file in the large file view is saved on this computer only.");
        return SaveResult::Error;
    }
    if ((largeActive_ || hexActive_) && !plumacode::paths::isRemote(plumacode::paths::absolute(path))) {
        // JS-05: a block at a time, without reading it all (a file of any size); read again
        // from the new file when it is the one opened.
        plumacode::ByteBuffer& buffer = largeActive_ ? large_->buffer() : hex_->view()->buffer();
        if (buffer.isComplete()) {
            const QString absolute = plumacode::paths::absolute(path);
            setReadOnly(true);
            progress_->setValue(0);
            progress_->show();
            const qint64 total = std::max<qint64>(1, buffer.size());
            auto progress = [this, total](qint64 written) {
                progress_->setValue(int(1000 * written / total));
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                return true;
            };
            QString message;
            saving_ = true;  // the progress lets events through: nothing else may start meanwhile
            const bool ok = largeActive_ ? large_->save(absolute, &message, progress) : buffer.saveTo(absolute, &message, progress);
            saving_ = false;
            progress_->hide();
            setReadOnly(false);
            if (!ok) {
                if (error) *error = message;
                return SaveResult::Error;
            }
            if (hexActive_) hex_->view()->update();
            if (largeActive_) largeDirty_ = false;
            emit modifiedChanged();
            written(absolute, localStamp(absolute));
            return SaveResult::Ok;
        }
    }
    if (hexActive_) {
        // HX-09: the bytes as they are. A large file is read as it is shown: all of it first,
        // before writing over it.
        plumacode::ByteBuffer& buffer = hex_->view()->buffer();
        if (!buffer.isComplete()) {
            // HX-21: a file on a server read as shown: all of it first.
            readRestFromServer({});
            if (error) *error = tr("The file is being read whole from the server; save again when it is.");
            return SaveResult::Busy;
        }
        QString message;
        if (!buffer.detachFromFile(&message)) {
            if (error) *error = message;
            return SaveResult::Error;
        }
        bytes = buffer.bytes();
    } else {
        std::optional<QByteArray> encoded = encodedText(error);
        if (!encoded) return SaveResult::Unencodable;
        bytes = std::move(*encoded);
    }
    const QString absolute = plumacode::paths::absolute(path);
    if (plumacode::paths::isRemote(absolute)) {
        // R-14: overwrite the file only if it is still what was opened (or still missing, for
        // a new one); Save As, only a file that is not there.
        std::optional<DiskStamp> expected;
        if (!overwrite) expected = absolute == path_ ? stamp_ : DiskStamp{};
        saveRemote(absolute, bytes, expected);
        return SaveResult::Saving;
    }

    QString writeError;
    if (!plumacode::writeAtomically(path, bytes, &writeError)) {
        if (error) *error = writeError;
        return SaveResult::Error;
    }
    editor_->markSaved();
    if (markdownActive_) markdown_->document()->setModified(false);
    if (hexActive_) hex_->view()->buffer().markSaved();
    written(absolute, localStamp(absolute));
    return SaveResult::Ok;
}

// R-NF-1: the document stays editable while it is written. What is written is the text of
// now, so the editor's save point moves to it at once; until the server confirms, the
// document still counts as modified (closing it or quitting keeps it), and if writing fails it
// stays so.
void DocumentTab::saveRemote(const QString& absolute, const QByteArray& bytes, const std::optional<DiskStamp>& expected) {
    saving_ = true;
    editor_->markSaved();
    if (markdownActive_) markdown_->document()->setModified(false);
    if (hexActive_) hex_->view()->buffer().markSaved();
    emit modifiedChanged();
    plumacode::FileSystem::forPath(absolute)->writeFile(
        absolute, bytes, expected, this, [this, absolute](plumacode::FileInfo info, plumacode::FileResult result) {
            saving_ = false;
            if (!result.ok()) {
                saveFailed_ = true;
                emit modifiedChanged();
                emit saveFinished(absolute, result);
                return;
            }
            written(absolute, info);
            emit saveFinished(absolute, result);
        });
}

void DocumentTab::written(const QString& absolute, const DiskStamp& stamp) {
    if (absolute != path_) {
        const bool wasUntitledPlain = path_.isEmpty() && language().lexer == nullptr;
        path_ = absolute;
        if (wasUntitledPlain) setLanguage(LanguageRegistry::forFile(path_, firstLine()));
    }
    stamp_ = stamp;
    savedSinceSwitch_ = true;
    format_.mixedLineEndings = false;  // the file now has a single style
    recovered_ = false;
    missing_ = false;
    viewDirty_ = false;
    saveFailed_ = false;
    if (markdownActive_) markdown_->setBaseDirectory(markdownBase());
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
}

void DocumentTab::moved(const QString& to) {
    if (primary_) return primary_->moved(to);
    const QString from = path_;
    path_ = to;
    if (QFileInfo(from).suffix() != QFileInfo(to).suffix() &&
        language().name == LanguageRegistry::forFile(from, firstLine()).name)
        setLanguage(LanguageRegistry::forFile(to, firstLine()));
    if (markdownActive_) markdown_->setBaseDirectory(markdownBase());
    emit formatChanged();
    emit modifiedChanged();
}

QString DocumentTab::markdownBase() const {
    if (primary_) return primary_->markdownBase();  // a preview's images are its document's
    // R-20: a file on a server has its images there; the image store reads them through it.
    if (isUntitled()) return {};
    return plumacode::paths::isRemote(path_) ? plumacode::paths::parent(path_) : QFileInfo(path_).absolutePath();
}

QStringList DocumentTab::selectedTextPieces(qsizetype limit) const {
    if (largeActive_ || hexActive_ || imageActive_) return {};
    if (!markdownActive_) return editor_->selectedTextPieces(limit);
    QString selected = markdown_->textCursor().selectedText();
    if (selected.isEmpty() || selected.size() > limit) return {};
    selected.replace(QChar::ParagraphSeparator, u'\n').replace(QChar::LineSeparator, u'\n');
    return selected.split(u'\n');
}

void DocumentTab::applySettings(const plumacode::Settings& settings, const plumacode::Theme& theme, int zoom) {
    const bool indentChanged = settings.indentUsingSpaces != indentUsingSpaces_ || settings.tabSize != tabSize_;
    indentUsingSpaces_ = settings.indentUsingSpaces;
    tabSize_ = settings.tabSize;
    detectIndentation_ = settings.detectIndentation;
    // An empty new document has nothing to keep: it takes the new indentation too.
    if (indentChanged && isPristine()) applyIndentation(false);
    settings_ = settings;
    theme_ = theme;
    zoom_ = zoom;
    // T-02: the theme's editor font, if it has one, else the settings'.
    editor_->setAppearance(theme, theme.editor.fontFamily.isEmpty() ? settings.fontFamily : theme.editor.fontFamily,
                           theme.editor.fontSize > 0 ? theme.editor.fontSize : settings.fontSize);
    editor_->setAutoCloseBrackets(settings.autoCloseBrackets);
    editor_->setMath(settings.mathEvaluate, settings.mathDecimalComma ? plumacode::math::Decimal::Comma : plumacode::math::Decimal::Point);
    editor_->setBracketPairColours(settings.bracketPairColorization);
    editor_->setDisplay(settings.display);
    editor_->setZoom(zoom);
    // DG-01, DG-07, DG-14: the change marks (the document's; a view shows them in its margin).
    editor_->setChangeMarginVisible(settings.gutterDiff);
    if (!primary_) {
        if (!changes_) changes_ = new ChangeMarkers(this);
        ChangeMarkers::Options options;
        options.enabled = settings.gutterDiff;
        options.maxBytes = qint64(settings.gutterDiffMaxSize) * 1024 * 1024;
        options.backend = settings.git == plumacode::Settings::Git::System ? git::Backend::System : git::Backend::Builtin;
        options.program = settings.gitPath;
        changes_->setOptions(options);
    }
    applyMarkdownAppearance();
    applyHexAppearance();
    applyLargeAppearance();
    applyImageAppearance();
    emit formatChanged();  // the status bar shows the indentation
}

void DocumentTab::applyIndentation(bool detect) {
    if (detect && editor_->detectIndentation()) return;
    editor_->setIndentation(!indentUsingSpaces_, tabSize_);
}

QByteArrayView DocumentTab::firstLine() const {
    const auto end = editor_->send(SCI_GETLINEENDPOSITION, 0);
    return QByteArrayView(reinterpret_cast<const char*>(editor_->send(SCI_GETRANGEPOINTER, 0, end)), end);
}

QString DocumentTab::fileName() const {
    if (primary_) return primary_->fileName();
    if (path_.isEmpty() && !loadingPath_.isEmpty()) return plumacode::paths::fileName(loadingPath_);
    if (path_.isEmpty()) return untitledName_.isEmpty() ? tr("untitled") : untitledName_;
    return plumacode::paths::fileName(path_);
}

bool DocumentTab::isPristine() const {
    if (primary_ || !views().isEmpty()) return false;  // a document shown twice is not replaced
    const bool empty = largeActive_ ? large_->buffer().isEmpty()
                       : hexActive_ ? hex_->view()->buffer().isEmpty()
                       : markdownActive_ ? markdown_->document()->isEmpty() : editor_->send(SCI_GETLENGTH) == 0;
    return path_.isEmpty() && !isLoading() && !isModified() && empty;
}

bool DocumentTab::isModified() const {
    if (primary_) return primary_->isModified();
    const bool edited = largeActive_ ? large_->isModified()
                        : hexActive_ ? hex_->view()->buffer().isModified()
                        : markdownActive_ ? markdown_->document()->isModified() : editor_->isModified();
    return formatDirty_ || recovered_ || missing_ || viewDirty_ || saving_ || saveFailed_ || edited ||
           (largeActive_ && largeDirty_);
}

DocumentTab::DiskState DocumentTab::compare(const DiskStamp& now) const {
    if (isUntitled() || !stamp_.exists) return DiskState::Unchanged;  // never on disk
    if (!now.exists) return DiskState::Deleted;
    return now == stamp_ ? DiskState::Unchanged : DiskState::Changed;
}

DocumentTab::DiskState DocumentTab::checkDisk() const {
    if (primary_) return primary_->checkDisk();
    if (isUntitled() || !stamp_.exists || plumacode::paths::isRemote(path_)) return DiskState::Unchanged;
    return compare(localStamp(path_));
}

void DocumentTab::checkDisk(std::function<void(DiskState state)> done) {
    if (primary_) return primary_->checkDisk(std::move(done));
    if (!plumacode::paths::isRemote(path_) || isUntitled() || !stamp_.exists) {
        done(checkDisk());
        return;
    }
    plumacode::FileSystem::forPath(path_)->stat(
        path_, this, [this, path = path_, done = std::move(done)](plumacode::FileInfo info, plumacode::FileResult result) {
            // Not connected, or the document changed meanwhile: nothing can be said now.
            if (!result.ok() || path != path_ || isLoading() || saving_) return;
            done(compare(info));
        });
}

void DocumentTab::acknowledgeDisk() {
    if (primary_) return primary_->acknowledgeDisk();
    if (isUntitled()) return;
    if (!plumacode::paths::isRemote(path_)) {
        stamp_ = localStamp(path_);
        return;
    }
    plumacode::FileSystem::forPath(path_)->stat(path_, this, [this, path = path_](plumacode::FileInfo info, plumacode::FileResult result) {
        if (result.ok() && path == path_) stamp_ = info;
    });
}

void DocumentTab::setMissingOnDisk(bool missing) {
    if (primary_) return primary_->setMissingOnDisk(missing);
    if (missing == missing_) return;
    missing_ = missing;
    emit modifiedChanged();
}

void DocumentTab::setEncoding(Encoding encoding) {
    if (primary_) return primary_->setEncoding(encoding);
    if (encoding == format_.encoding) return;
    format_.encoding = encoding;
    setFormatDirty(true);
    emit formatChanged();
}

void DocumentTab::setLineEnding(LineEnding ending) {
    if (primary_) return primary_->setLineEnding(ending);
    if (ending == format_.lineEnding && !format_.mixedLineEndings) return;
    format_.lineEnding = ending;
    format_.mixedLineEndings = false;
    setFormatDirty(true);
    emit formatChanged();
}

bool DocumentTab::canEncode() const {
    if (primary_) return primary_->canEncode();
    if (format_.encoding != Encoding::Latin1) return true;  // Unicode encodings hold any text
    return plumacode::encodeText(QString::fromUtf8(content()), format_).has_value();
}

const Language& DocumentTab::language() const {
    if (primary_) return primary_->language();
    if (largeActive_) return large_->language();
    return editor_->language();
}

void DocumentTab::setLanguage(const Language& language) {
    if (primary_) return primary_->setLanguage(language);
    // Another language for a document in the Markdown view: it moves to the code editor.
    if (markdownActive_ && !isMarkdownLanguage(language)) {
        const bool dirty = isModified();
        showCode(markdown_->text().toUtf8());
        viewDirty_ = dirty;
        emit modifiedChanged();
    }
    editor_->setLanguage(language);
    if (large_) large_->setLanguage(language);
    emit formatChanged();
}

void DocumentTab::setFormatDirty(bool dirty) {
    if (dirty == formatDirty_) return;
    formatDirty_ = dirty;
    emit modifiedChanged();
}

void DocumentTab::setLocked(bool locked) {
    if (locked == locked_) return;
    locked_ = locked;
    setReadOnly(isLoading() || waiting_);
}

void DocumentTab::setReadOnly(bool readOnly) {
    readOnly = readOnly || locked_;
    editor_->send(SCI_SETREADONLY, readOnly ? 1 : 0);
    if (markdown_) markdown_->setReadOnly(readOnly);
    if (hex_) hex_->view()->setReadOnly(readOnly);
    if (large_) large_->setReadOnly(readOnly);
}

void DocumentTab::setAccessibleTitle(const QString& title) {
    accessibleTitle_ = title;
    editor_->setAccessibleName(title);
    if (markdown_) markdown_->setAccessibleName(title);
    if (hex_) hex_->view()->setAccessibleName(title);
    if (image_) image_->setAccessibleName(title);
}

// --- Hex editor (HX-09) --------------------------------------------------------------------

DocumentTab::LoadResult DocumentTab::loadHex(const QString& absolute, std::optional<QByteArray> bytes, const DiskStamp& stamp,
                                             QString& message) {
    std::optional<plumacode::ByteBuffer> buffer =
        bytes ? std::optional(plumacode::ByteBuffer(std::move(*bytes))) : plumacode::ByteBuffer::fromFile(absolute, &message);
    if (!buffer) return LoadResult::Error;
    return loadHexBuffer(absolute, std::move(*buffer), stamp);
}

namespace {
qint64 serverHexLimitBytes = 64 << 20;
}  // namespace

qint64 DocumentTab::serverHexLimit() {
    return serverHexLimitBytes;
}

void DocumentTab::setServerHexLimit(qint64 bytes) {
    serverHexLimitBytes = bytes;
}

DocumentTab::LoadResult DocumentTab::loadServerHex(const QString& absolute, const plumacode::FileInfo& info, QByteArray first,
                                                   QString&) {
    // Each block as it is shown, through the server's agent; a reply for a buffer since
    // replaced goes nowhere (ByteBuffer keeps its source only while it lives).
    const quint64 generation = hexGeneration_ + 1;
    QPointer<DocumentTab> self(this);
    auto fetch = [self, absolute, generation](qint64 offset, qint64 length, plumacode::ByteBuffer::Deliver deliver) {
        if (!self) return;
        plumacode::FileSystem::forPath(absolute)->readRange(
            absolute, offset, length, self, [self, generation, deliver](QByteArray bytes, plumacode::FileInfo, plumacode::FileResult result) {
                if (!self || !result.ok()) return;  // asked again when shown again
                deliver(std::move(bytes));
                if (self->hexGeneration_ == generation && self->hex_) self->hex_->view()->bytesArrived();
            });
    };
    const LoadResult loaded = loadHexBuffer(absolute, plumacode::ByteBuffer::fromServer(info.size, std::move(first), fetch), info);
    return loaded;
}

void DocumentTab::readRestFromServer(std::function<void()> then) {
    if (then) afterRest_.append(std::move(then));
    if (readingRest_ || !hex_) return;
    readingRest_ = true;
    const quint64 generation = hexGeneration_;
    const QString absolute = path_;
    const qint64 size = hex_->view()->buffer().size();
    hex_->setServerProgress(tr("Reading the whole file from the server…"));
    plumacode::FileSystem::forPath(absolute)->readFile(
        absolute, this,
        [this, generation](qint64 received, qint64 total) {
            if (hexGeneration_ != generation || !hex_ || total <= 0) return;
            hex_->setServerProgress(tr("Reading the whole file from the server: %1%").arg(received * 100 / total));
        },
        [this, generation, size](QByteArray bytes, plumacode::FileInfo, plumacode::FileResult result) {
            if (hexGeneration_ != generation || !hex_) return;  // for a buffer since replaced
            readingRest_ = false;
            QList<std::function<void()>> waiting;
            std::swap(waiting, afterRest_);
            if (!result.ok()) {
                hex_->setServerProgress(tr("The file could not be read from the server: %1").arg(result.message));
                return;
            }
            if (bytes.size() != size || !hex_->view()->completeWith(std::move(bytes))) {
                hex_->setServerProgress(tr("The file changed on the server meanwhile: open it again."));
                return;
            }
            for (const auto& then : waiting) then();
        });
}

void DocumentTab::reloadRemoteHex(const QString& absolute) {
    plumacode::FileSystem* fs = plumacode::FileSystem::forPath(absolute);
    fs->readRange(absolute, 0, plumacode::ByteBuffer::kServerBlock, this,
                  [this, fs, absolute](QByteArray first, plumacode::FileInfo info, plumacode::FileResult result) {
        QString message = result.message;
        if (result.ok() && first.size() < info.size && info.size > serverHexLimit()) {
            const bool ok = loadServerHex(absolute, info, std::move(first), message) == LoadResult::Ok;
            emit loadFinished(ok, message);
            return;
        }
        if (result.ok() && first.size() >= info.size) {
            const bool ok = loadHex(absolute, std::move(first), info, message) == LoadResult::Ok;
            emit loadFinished(ok, message);
            return;
        }
        if (!result.ok()) {
            emit loadFinished(false, message);
            return;
        }
        fs->readFile(absolute, this, [](qint64, qint64) {},
                     [this, absolute](QByteArray bytes, plumacode::FileInfo info, plumacode::FileResult result) {
                         QString message = result.message;
                         const bool ok = result.ok() && loadHex(absolute, std::move(bytes), info, message) == LoadResult::Ok;
                         emit loadFinished(ok, message);
                     });
    });
}

DocumentTab::LoadResult DocumentTab::loadHexBuffer(const QString& absolute, plumacode::ByteBuffer buffer, const DiskStamp& stamp) {
    cancelLoad();
    const bool samePath = absolute == path_;
    const bool image = wantsImage(absolute, samePath);
    path_ = absolute;
    format_ = {};
    forcedEncoding_.reset();
    verbatim_ = false;
    stamp_ = stamp;
    recovered_ = false;
    missing_ = false;
    viewDirty_ = false;
    saveFailed_ = false;
    if (markdownActive_) showCode({});
    editor_->setContent({});
    if (!samePath) setLanguage(LanguageRegistry::forPath(path_));
    const qint64 caret = samePath && hexActive_ ? hex_->view()->caret() : 0;
    showHex(std::move(buffer));
    if (caret > 0) hex_->view()->setCaret(caret);  // a reload stays where it was
    setFormatDirty(false);
    endImageLoad(image);
    emit formatChanged();
    emit modifiedChanged();
    return LoadResult::Ok;
}

void DocumentTab::showHex(plumacode::ByteBuffer buffer) {
    leaveImage();
    if (largeActive_) leaveLarge();
    dropLargeHistory();
    if (!hex_) {
        hex_ = new HexEditor(this);
        hex_->hide();
        layout()->addWidget(hex_);
        HexView* view = hex_->view();
        view->setAccessibleName(accessibleTitle_);
        connect(view, &HexView::caretMoved, this, &DocumentTab::caretMoved);
        connect(view, &HexView::contentChanged, this, &DocumentTab::contentChanged);
        connect(view, &HexView::modifiedChanged, this, &DocumentTab::modifiedChanged);
        applyHexAppearance();
        hex_->setInspectorVisible(hexInspector_);
        view->setFetchAll([this](std::function<void()> then) { readRestFromServer(std::move(then)); });  // HX-21
        hex_->view()->setDisplay(hexDisplay_);
    }
    const bool hadFocus = editor_->hasFocus() || (markdown_ && markdown_->hasFocus());
    if (markdownActive_) {
        markdown_->hide();
        markdown_->setMarkdown({}, {});
        markdownActive_ = false;
    }
    ++hexGeneration_;  // HX-21: what was being read for the last buffer is not for this one
    readingRest_ = false;
    afterRest_.clear();
    hex_->view()->setBuffer(std::move(buffer));
    hexActive_ = true;
    editor_->hide();
    hex_->show();
    setFocusProxy(hex_);
    if (hadFocus) hex_->setFocus();
}

void DocumentTab::leaveHex() {
    leaveImage();
    const bool hadFocus = hex_->isAncestorOf(QApplication::focusWidget());
    hexActive_ = false;
    hex_->closeBar();
    hex_->view()->setPartner(nullptr);  // HX-12: a comparison ends
    hex_->hide();
    hex_->view()->setBuffer(plumacode::ByteBuffer());  // the code editor does not keep a second copy
    editor_->show();
    setFocusProxy(editor_);
    if (hadFocus) editor_->setFocus();
}

void DocumentTab::setHexInspectorVisible(bool visible) {
    hexInspector_ = visible;
    if (hex_) hex_->setInspectorVisible(visible);
}

void DocumentTab::setHexDisplay(const plumacode::hextools::Display& display) {
    hexDisplay_ = display;
    if (hex_) hex_->view()->setDisplay(display);
}

void DocumentTab::applyHexAppearance() {
    if (!hex_) return;
    // The code editor's font: the theme's, else the settings'.
    hex_->view()->setAppearance(theme_, theme_.editor.fontFamily.isEmpty() ? settings_.fontFamily : theme_.editor.fontFamily,
                                theme_.editor.fontSize > 0 ? theme_.editor.fontSize : settings_.fontSize, zoom_);
    hex_->view()->setBytesPerRow(settings_.hexBytesPerRow);
    hex_->view()->setSmoothScrolling(settings_.display.smoothScrolling);
    hex_->setMinimapVisible(settings_.hexMinimap);
}

void DocumentTab::applyLargeAppearance() {
    if (!large_) return;
    large_->setAppearance(theme_, theme_.editor.fontFamily.isEmpty() ? settings_.fontFamily : theme_.editor.fontFamily,
                          theme_.editor.fontSize > 0 ? theme_.editor.fontSize : settings_.fontSize, zoom_);
    large_->setSmoothScrolling(settings_.display.smoothScrolling);
    large_->setTabWidth(int(editor_->send(SCI_GETTABWIDTH)));
    large_->setIndentUnit(editor_->indentUnit());
}

DocumentTab::LoadResult DocumentTab::loadInLargeView(const QString& path, QString* error) {
    if (primary_) return primary_->loadInLargeView(path, error);
    if (plumacode::paths::isRemote(path)) {
        if (error) *error = tr("The large file view opens files of this computer only.");
        return LoadResult::Error;
    }
    if (!views().isEmpty()) {
        if (error) *error = tr("Close the other views of this document first.");
        return LoadResult::Error;
    }
    cancelLoad();
    const QString absolute = QFileInfo(path).absoluteFilePath();
    const DiskStamp stamp = localStamp(absolute);
    ensureLarge();
    QString message;
    if (!large_->open(absolute, &message)) {
        if (error) *error = message;
        return LoadResult::Error;
    }
    const bool hadFocus = isAncestorOf(QApplication::focusWidget());
    if (markdownActive_) showCode({});
    if (hexActive_) leaveHex();
    leaveImage();
    editor_->setContent({});
    path_ = absolute;
    format_ = {};
    format_.lineEnding = large_->lineEnding() == "\r\n" ? LineEnding::CRLF : LineEnding::LF;
    forcedEncoding_.reset();
    verbatim_ = false;
    stamp_ = stamp;
    recovered_ = missing_ = viewDirty_ = saveFailed_ = false;
    largeFromEditor_ = largeDirty_ = largeBehind_ = savedSinceSwitch_ = false;
    setLanguage(LanguageRegistry::forPath(path_));
    showLarge();
    if (hadFocus) large_->setFocus();
    setFormatDirty(false);
    emit documentReplaced();
    emit formatChanged();
    emit modifiedChanged();
    emit loadFinished(true, {});
    return LoadResult::Ok;
}

void DocumentTab::leaveLarge(bool close) {
    const bool hadFocus = large_->isAncestorOf(QApplication::focusWidget());
    largeActive_ = false;
    large_->hide();
    if (close) large_->close();  // lets go of the file
    editor_->show();
    setFocusProxy(editor_);
    if (hadFocus) editor_->setFocus();
}

void DocumentTab::ensureLarge() {
    if (large_) return;
    large_ = new LargeTextView(this);
    large_->hide();
    layout()->addWidget(large_);
    large_->setAccessibleName(accessibleTitle_);
    connect(large_, &LargeTextView::caretMoved, this, &DocumentTab::caretMoved);
    connect(large_, &LargeTextView::contentChanged, this, &DocumentTab::contentChanged);
    connect(large_, &LargeTextView::modificationChanged, this, &DocumentTab::modifiedChanged);
}

void DocumentTab::showLarge() {
    const bool hadFocus = isAncestorOf(QApplication::focusWidget());
    large_->setLanguage(language());
    applyLargeAppearance();
    large_->setReadOnly(locked_ || editor_->send(SCI_GETREADONLY));
    largeActive_ = true;
    editor_->hide();
    large_->show();
    setFocusProxy(large_);
    if (hadFocus) large_->setFocus();
}

std::optional<QByteArray> DocumentTab::encodedText(QString* error) const {
    if (format_.encoding == Encoding::Utf8 && format_.lineEnding == LineEnding::LF) return content();  // already the file's format
    std::optional<QByteArray> encoded = plumacode::encodeText(QString::fromUtf8(content()), format_);
    if (!encoded && error)
        *error = tr("The text cannot be saved as %1.").arg(QLatin1StringView(plumacode::encodingName(format_.encoding)));
    return encoded;
}

bool DocumentTab::toggleHexMode(QString* error) {
    auto refuse = [&](const QString& why) {
        if (error) *error = why;
        return false;
    };
    if (primary_) return refuse(tr("A second view of a document cannot be shown in hexadecimal."));
    if (largeActive_) return refuse(tr("A file in the large file view cannot be shown in hexadecimal."));
    if (isLoading() || saving_ || waiting_) return refuse(tr("Wait until the file has loaded or saved."));
    if (!views().isEmpty()) return refuse(tr("Close the other views of this document first."));
    const bool dirty = isModified();
    if (!hexActive_) {
        // The bytes the file would have if saved now.
        std::optional<QByteArray> bytes = encodedText(error);
        if (!bytes) return false;
        editor_->setContent({});
        showHex(plumacode::ByteBuffer(std::move(*bytes)));
    } else {
        // Back to text, decoded as a file being opened: a binary one verbatim (F-10).
        if (!hex_->view()->buffer().isComplete()) {
            readRestFromServer({});
            return refuse(tr("The file is being read whole from the server; try again when it is."));
        }
        const QByteArray bytes = hex_->view()->buffer().bytes();
        const bool binary = plumacode::looksBinary(QByteArrayView(bytes).first(std::min(bytes.size(), kBinaryProbeBytes)));
        plumacode::DecodeOptions options;
        options.verbatim = binary;
        QByteArray utf8;
        const std::optional<plumacode::TextFormat> format = plumacode::decodeToUtf8(bytes, options, [&](QByteArrayView piece, qsizetype) {
            utf8.append(piece);
            return true;
        });
        if (!format) return refuse(tr("The bytes cannot be shown as text."));
        leaveHex();
        editor_->setContent(utf8);
        format_ = *format;
        verbatim_ = binary;
        forcedEncoding_.reset();
        applyIndentation(detectIndentation_);
    }
    viewDirty_ = dirty;  // the unsaved changes went along
    emit formatChanged();
    emit modifiedChanged();
    emit caretMoved();
    return true;
}

// IM-01: the image preview.

bool DocumentTab::isImage() const {
    return !isUntitled() && (ImagePreview::canShow(path()) || plumacode::pdf::View::canShow(path()));
}

bool DocumentTab::isPdf() const {
    return !isUntitled() && plumacode::pdf::View::canShow(path());
}

QWidget* DocumentTab::previewWidget() const {
    return pdfShown_ ? static_cast<QWidget*>(pdf_) : image_;
}

QWidget* DocumentTab::codeWidget() const {
    if (hexActive_) return hex_;
    return markdownActive_ ? static_cast<QWidget*>(markdown_) : editor_;
}

bool DocumentTab::wantsImage(const QString& path, bool samePath) const {
    if (samePath) return imageActive_;  // a reload stays as it was
    return settings_.imagePreview && (ImagePreview::canShow(path) || plumacode::pdf::View::canShow(path));
}

void DocumentTab::endImageLoad(bool image) {
    if (image) showImage();
    else leaveImage();
}

void DocumentTab::showImage() {
    const bool pdf = plumacode::pdf::View::canShow(path());
    if (pdf && !pdf_) {
        pdf_ = new plumacode::pdf::View(this);
        pdf_->hide();
        pdf_->setAccessibleName(accessibleTitle_);
        layout()->addWidget(pdf_);
        connect(pdf_, &plumacode::pdf::View::viewChanged, this, &DocumentTab::caretMoved);  // the status bar
        connect(pdf_, &plumacode::pdf::View::openText, this, &DocumentTab::openTextRequested);
    }
    if (!pdf && !image_) {
        image_ = new ImagePreview(this);
        image_->hide();
        image_->setAccessibleName(accessibleTitle_);
        layout()->addWidget(image_);
        connect(image_, &ImagePreview::viewChanged, this, &DocumentTab::caretMoved);  // the status bar
    }
    if (!imageTimer_) {
        imageTimer_ = new QTimer(this);
        imageTimer_->setSingleShot(true);
        imageTimer_->setInterval(250);
        connect(imageTimer_, &QTimer::timeout, this, &DocumentTab::refreshImage);
        // The text changed (in another view, or by Undo from the menu): the image follows.
        connect(this, &DocumentTab::contentChanged, imageTimer_, [this] {
            if (imageActive_) imageTimer_->start();
        });
    }
    applyImageAppearance();
    QWidget* code = codeWidget();
    const bool hadFocus = code->hasFocus() || code->isAncestorOf(QApplication::focusWidget());
    if (imageActive_ && pdfShown_ != pdf) previewWidget()->hide();  // the name changed kind
    imageActive_ = true;
    pdfShown_ = pdf;
    refreshImage();
    code->hide();
    previewWidget()->show();
    setFocusProxy(previewWidget());
    if (hadFocus) previewWidget()->setFocus();
}

void DocumentTab::leaveImage() {
    if (!imageActive_) return;
    QWidget* preview = previewWidget();
    const bool hadFocus = preview->isAncestorOf(QApplication::focusWidget());
    imageActive_ = false;
    imageTimer_->stop();
    preview->hide();
    if (pdfShown_) pdf_->clear();
    else image_->clear();
    QWidget* code = codeWidget();
    code->show();
    setFocusProxy(code);
    if (hadFocus) code->setFocus();
}

void DocumentTab::refreshImage() {
    if (!imageActive_) return;
    const QString suffix = QFileInfo(path()).suffix();
    if (pdfShown_) {
        refreshPdf();
        return;
    }
    if (hexActive_) {
        const plumacode::ByteBuffer& buffer = hex_->view()->buffer();
        if (!buffer.isComplete()) {
            // HX-21: a large file on a server is read whole first.
            image_->setWaiting();
            readRestFromServer([this] { refreshImage(); });
            return;
        }
        image_->setData(buffer.bytes(), suffix);
        return;
    }
    // The bytes the file would have if saved now (an SVG may say it is not UTF-8).
    const std::optional<QByteArray> bytes = document()->encodedText(nullptr);
    image_->setData(bytes ? *bytes : content(), suffix);
}

void DocumentTab::applyImageAppearance() {
    if (image_) image_->setColors(QColor(QRgb(theme_.editor.background)), QColor(QRgb(theme_.editor.foreground)));
    if (pdf_) pdf_->setColors(QColor(QRgb(theme_.editor.background)), QColor(QRgb(theme_.editor.foreground)));
}

// PDF-01: a file of this computer, unchanged, is read by LaminaPDF from disk as it needs it (a
// large one is not read whole); bytes changed in the hex editor, or a file on a server, from
// memory.
void DocumentTab::refreshPdf() {
    const bool local = plumacode::FileSystem::forPath(path()) == plumacode::FileSystem::local();
    if (!isModified() && local && QFileInfo::exists(path())) {
        pdf_->setFile(path());
        return;
    }
    if (hexActive_) {
        const plumacode::ByteBuffer& buffer = hex_->view()->buffer();
        if (!buffer.isComplete()) {
            pdf_->setWaiting();
            readRestFromServer([this] { refreshImage(); });
            return;
        }
        pdf_->setData(buffer.bytes(), path());
        return;
    }
    const std::optional<QByteArray> bytes = document()->encodedText(nullptr);
    pdf_->setData(bytes ? *bytes : content(), path());
}

bool DocumentTab::toggleImagePreview() {
    if (!isImage() || isLoading()) return false;
    if (imageActive_) leaveImage();
    else showImage();
    emit formatChanged();
    emit caretMoved();
    return true;
}
