// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/DocumentTab.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProgressBar>
#include <QSaveFile>
#include <QSemaphore>
#include <QThreadPool>
#include <QTimeZone>
#include <QTimer>
#include <QVBoxLayout>

#include <ILoader.h>
#include <Scintilla.h>

#include <atomic>

#include "editor/EditorView.h"
#include "ui/InfoBar.h"

using plumacode::Encoding;
using plumacode::LineEnding;

namespace {

constexpr qsizetype kBinaryProbeBytes = 8 * 1024;
qint64 backgroundThreshold = 1024 * 1024;

void releaseDocument(void* document) {
    if (document) static_cast<Scintilla::IDocumentEditable*>(document)->Release();
}

QString notValidIn(Encoding encoding) {
    return DocumentTab::tr("The file is not valid %1.").arg(QLatin1StringView(plumacode::encodingName(encoding)));
}

// Feeds a file into a Scintilla loader. Runs on the GUI thread for small files and on a pool
// thread for large ones. Returns the format, or nullopt with `error` set (or cancelled).
std::optional<plumacode::TextFormat> decodeInto(QFile& file, Scintilla::ILoader* loader,
                                                const plumacode::DecodeOptions& options,
                                                const std::function<bool(qsizetype consumed)>& keepGoing,
                                                QString& error) {
    const qint64 size = file.size();
    QByteArray buffer;
    QByteArrayView bytes;
    uchar* mapped = size > 0 ? file.map(0, size) : nullptr;  // no copy of large files
    if (mapped) {
        bytes = QByteArrayView(reinterpret_cast<const char*>(mapped), size);
    } else {
        buffer = file.readAll();
        if (file.error() != QFileDevice::NoError) {
            error = file.errorString();
            return std::nullopt;
        }
        bytes = buffer;
    }
    bool failed = false;
    std::optional<plumacode::TextFormat> format =
        plumacode::decodeToUtf8(bytes, options, [&](QByteArrayView utf8, qsizetype consumed) {
            if (loader->AddData(utf8.data(), utf8.size()) != SC_STATUS_OK) {
                failed = true;
                return false;
            }
            return keepGoing(consumed);
        });
    if (mapped) file.unmap(mapped);
    if (failed) error = DocumentTab::tr("Not enough memory to open the file.");
    else if (!format && options.encoding) error = notValidIn(*options.encoding);
    return format;
}

}  // namespace

// A background load. The GUI thread owns the tab; the worker only touches the job and the
// loader, and reports back through the application object.
struct DocumentTab::LoadJob {
    std::atomic<bool> cancelled{false};
    std::atomic<qint64> consumed{0};
    qint64 total = 1;
    QSemaphore done;
};

DocumentTab::DiskStamp DocumentTab::DiskStamp::of(const QString& path) {
    const QFileInfo info(path);
    DiskStamp stamp;
    stamp.exists = info.exists();
    if (stamp.exists) {
        stamp.size = info.size();
        stamp.modified = info.lastModified(QTimeZone::UTC);
    }
    return stamp;
}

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
    connect(editor_, &ScintillaEditBase::updateUi, this, [this](Scintilla::Update) { emit caretMoved(); });
    connect(editor_, &ScintillaEditBase::notifyChange, this, &DocumentTab::contentChanged);
}

DocumentTab::~DocumentTab() {
    cancelLoad();
}

QWidget* DocumentTab::viewport() const {
    return editor_->viewport();
}

qint64 DocumentTab::backgroundLoadThreshold() {
    return backgroundThreshold;
}

void DocumentTab::setBackgroundLoadThreshold(qint64 bytes) {
    backgroundThreshold = bytes;
}

double DocumentTab::loadProgress() const {
    return job_ ? double(job_->consumed.load()) / double(job_->total) : 0.0;
}

DocumentTab::LoadResult DocumentTab::load(const QString& path, QString* error, bool allowBinary,
                                          std::optional<Encoding> encoding) {
    QString message;
    auto fail = [&](LoadResult result) {
        if (error) *error = message;
        return result;
    };
    const DiskStamp stamp = DiskStamp::of(path);  // before reading: a later change is noticed
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        message = file.errorString();
        return fail(LoadResult::Error);
    }
    const bool binary = !encoding && plumacode::looksBinary(file.peek(kBinaryProbeBytes));
    if (binary && !allowBinary) return LoadResult::Binary;

    plumacode::DecodeOptions options;
    options.encoding = encoding;
    options.verbatim = binary;  // a binary opened anyway is kept byte for byte
    const QString absolute = QFileInfo(path).absoluteFilePath();
    std::optional<ViewState> view;
    if (absolute == path_ && !isUntitled()) {
        view = ViewState{editor_->send(SCI_LINEFROMPOSITION, editor_->send(SCI_GETCURRENTPOS)),
                         editor_->send(SCI_GETFIRSTVISIBLELINE)};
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
    auto job = std::make_shared<LoadJob>();
    job->total = std::max<qint64>(1, QFileInfo(path).size());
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

    QThreadPool::globalInstance()->start([job, loader, absolute, options, stamp, view, self = QPointer<DocumentTab>(this)] {
        QString message;
        void* document = nullptr;
        std::optional<plumacode::TextFormat> format;
        QFile file(absolute);
        if (!file.open(QIODevice::ReadOnly)) {
            message = file.errorString();
        } else {
            format = decodeInto(file, loader, options, [&job](qsizetype consumed) {
                job->consumed = consumed;
                return !job->cancelled.load();
            }, message);
        }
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
            self->job_.reset();
            self->loadingPath_.clear();
            self->progressTimer_->stop();
            self->progress_->hide();
            self->setReadOnly(false);
            if (!format) {
                emit self->loadFinished(false, message.isEmpty() ? tr("The file could not be read.") : message);
                return;
            }
            self->finishLoad(absolute, *format, document, stamp, view);
            emit self->loadFinished(true, {});
        }, Qt::QueuedConnection);
    });
    return LoadResult::Loading;
}

DocumentTab::LoadResult DocumentTab::reload(QString* error) {
    if (isUntitled()) return LoadResult::Error;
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
    path_ = path;
    format_ = format;
    stamp_ = stamp;
    recovered_ = false;
    missing_ = false;
    editor_->adoptDocument(document);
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
    emit formatChanged();
    emit modifiedChanged();
}

void DocumentTab::startNew(const QString& path) {
    cancelLoad();
    path_ = path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
    format_ = {};
    forcedEncoding_.reset();
    verbatim_ = false;
    recovered_ = false;
    missing_ = false;
    stamp_ = {};
    editor_->setContent({});
    applyIndentation(false);
    setLanguage(path_.isEmpty() ? LanguageRegistry::plainText() : LanguageRegistry::forPath(path_));
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
}

void DocumentTab::restore(const QString& path, const plumacode::TextFormat& format, const QString& language,
                          const QByteArray& utf8, const DiskStamp& stamp) {
    cancelLoad();
    path_ = path;
    format_ = format;
    forcedEncoding_.reset();
    verbatim_ = false;
    stamp_ = stamp;
    missing_ = false;
    editor_->setContent(utf8);
    Language chosen = LanguageRegistry::forFile(path_, firstLine());
    for (const Language& l : LanguageRegistry::all())
        if (l.name == language) chosen = l;
    setLanguage(chosen);
    applyIndentation(detectIndentation_);
    recovered_ = true;
    emit formatChanged();
    emit modifiedChanged();
}

DocumentTab::SaveResult DocumentTab::save(const QString& path, QString* error) {
    if (isLoading()) {
        if (error) *error = tr("The file is still loading.");
        return SaveResult::Busy;
    }
    QByteArray bytes;
    if (format_.encoding == Encoding::Utf8 && format_.lineEnding == LineEnding::LF) {
        bytes = editor_->content();  // the buffer is already in the file's format
    } else {
        std::optional<QByteArray> encoded = plumacode::encodeText(QString::fromUtf8(editor_->content()), format_);
        if (!encoded) {
            if (error)
                *error = tr("The text cannot be saved as %1.").arg(QLatin1StringView(plumacode::encodingName(format_.encoding)));
            return SaveResult::Unencodable;
        }
        bytes = std::move(*encoded);
    }

    QSaveFile out(path);  // NF-05: atomic, the old file stays intact if writing fails
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        if (error) *error = out.errorString();
        return SaveResult::Error;
    }
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (absolute != path_) {
        const bool wasUntitledPlain = path_.isEmpty() && language().lexer == nullptr;
        path_ = absolute;
        if (wasUntitledPlain) setLanguage(LanguageRegistry::forFile(path_, firstLine()));
    }
    stamp_ = DiskStamp::of(path_);
    format_.mixedLineEndings = false;  // the file now has a single style
    recovered_ = false;
    missing_ = false;
    editor_->markSaved();
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
    return SaveResult::Ok;
}

void DocumentTab::applySettings(const plumacode::Settings& settings, const plumacode::Theme& theme, int zoom) {
    const bool indentChanged = settings.indentUsingSpaces != indentUsingSpaces_ || settings.tabSize != tabSize_;
    indentUsingSpaces_ = settings.indentUsingSpaces;
    tabSize_ = settings.tabSize;
    detectIndentation_ = settings.detectIndentation;
    // An empty new document has nothing to keep: it takes the new indentation too.
    if (indentChanged && isPristine()) applyIndentation(false);
    editor_->setAppearance(theme, settings.fontFamily, settings.fontSize);
    editor_->setZoom(zoom);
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
    if (path_.isEmpty() && !loadingPath_.isEmpty()) return QFileInfo(loadingPath_).fileName();
    return path_.isEmpty() ? tr("untitled") : QFileInfo(path_).fileName();
}

bool DocumentTab::isPristine() const {
    return path_.isEmpty() && !isLoading() && !isModified() && editor_->send(SCI_GETLENGTH) == 0;
}

bool DocumentTab::isModified() const {
    return formatDirty_ || recovered_ || missing_ || editor_->isModified();
}

DocumentTab::DiskState DocumentTab::checkDisk() const {
    if (isUntitled() || !stamp_.exists) return DiskState::Unchanged;  // never on disk
    const DiskStamp now = DiskStamp::of(path_);
    if (!now.exists) return DiskState::Deleted;
    return now == stamp_ ? DiskState::Unchanged : DiskState::Changed;
}

void DocumentTab::acknowledgeDisk() {
    if (!isUntitled()) stamp_ = DiskStamp::of(path_);
}

void DocumentTab::setMissingOnDisk(bool missing) {
    if (missing == missing_) return;
    missing_ = missing;
    emit modifiedChanged();
}

void DocumentTab::setEncoding(Encoding encoding) {
    if (encoding == format_.encoding) return;
    format_.encoding = encoding;
    setFormatDirty(true);
    emit formatChanged();
}

void DocumentTab::setLineEnding(LineEnding ending) {
    if (ending == format_.lineEnding && !format_.mixedLineEndings) return;
    format_.lineEnding = ending;
    format_.mixedLineEndings = false;
    setFormatDirty(true);
    emit formatChanged();
}

bool DocumentTab::canEncode() const {
    if (format_.encoding != Encoding::Latin1) return true;  // Unicode encodings hold any text
    return plumacode::encodeText(QString::fromUtf8(editor_->content()), format_).has_value();
}

const Language& DocumentTab::language() const {
    return editor_->language();
}

void DocumentTab::setLanguage(const Language& language) {
    editor_->setLanguage(language);
    emit formatChanged();
}

void DocumentTab::setFormatDirty(bool dirty) {
    if (dirty == formatDirty_) return;
    formatDirty_ = dirty;
    emit modifiedChanged();
}

void DocumentTab::setReadOnly(bool readOnly) {
    editor_->send(SCI_SETREADONLY, readOnly ? 1 : 0);
}
