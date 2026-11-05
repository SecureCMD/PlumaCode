// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "ui/DocumentTab.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QVBoxLayout>

#include <Scintilla.h>

#include "editor/EditorView.h"

using plumacode::Encoding;
using plumacode::LineEnding;

DocumentTab::DocumentTab(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    editor_ = new EditorView(this);
    layout->addWidget(editor_);
    setFocusProxy(editor_);

    connect(editor_, &ScintillaEditBase::savePointChanged, this, [this](bool) { emit modifiedChanged(); });
    connect(editor_, &ScintillaEditBase::updateUi, this, [this](Scintilla::Update) { emit caretMoved(); });
}

QWidget* DocumentTab::viewport() const {
    return editor_->viewport();
}

DocumentTab::LoadResult DocumentTab::load(const QString& path, QString* error, bool allowBinary,
                                          std::optional<Encoding> encoding) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return LoadResult::Error;
    }
    const QByteArray bytes = file.readAll();
    if (!allowBinary && !encoding && plumacode::looksBinary(bytes)) return LoadResult::Binary;

    plumacode::DecodedText decoded;
    if (!encoding && plumacode::looksBinary(bytes)) {
        // A binary opened anyway is kept verbatim: one character per byte and no line ending
        // conversion, so saving it unchanged writes the same bytes.
        decoded.text = QString::fromLatin1(bytes);
        decoded.format = {Encoding::Latin1, LineEnding::LF, false};
    } else if (encoding) {
        std::optional<plumacode::DecodedText> forced = plumacode::decodeTextAs(bytes, *encoding);
        if (!forced) {
            if (error) *error = tr("The file is not valid %1.").arg(QLatin1StringView(plumacode::encodingName(*encoding)));
            return LoadResult::InvalidEncoding;
        }
        decoded = std::move(*forced);
    } else {
        decoded = plumacode::decodeText(bytes);
    }

    const bool samePath = QFileInfo(path).absoluteFilePath() == path_;
    path_ = QFileInfo(path).absoluteFilePath();
    format_ = decoded.format;
    // A plain UTF-8 file with '\n' endings is already in the buffer's format: no conversion.
    if (format_.encoding == Encoding::Utf8 && format_.lineEnding == LineEnding::LF && !format_.mixedLineEndings)
        editor_->setContent(bytes);
    else
        editor_->setContent(decoded.text.toUtf8());
    if (!samePath) setLanguage(LanguageRegistry::forPath(path_));
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
    return LoadResult::Ok;
}

void DocumentTab::startNew(const QString& path) {
    path_ = path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
    format_ = {};
    editor_->setContent({});
    setLanguage(path_.isEmpty() ? LanguageRegistry::plainText() : LanguageRegistry::forPath(path_));
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
}

DocumentTab::SaveResult DocumentTab::save(const QString& path, QString* error) {
    const QByteArray utf8 = editor_->content();
    QByteArray bytes;
    if (format_.encoding == Encoding::Utf8 && format_.lineEnding == LineEnding::LF) {
        bytes = utf8;  // the buffer is already in the file's format
    } else {
        std::optional<QByteArray> encoded = plumacode::encodeText(QString::fromUtf8(utf8), format_);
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
        if (wasUntitledPlain) setLanguage(LanguageRegistry::forPath(path_));
    }
    format_.mixedLineEndings = false;  // the file now has a single style
    editor_->markSaved();
    setFormatDirty(false);
    emit formatChanged();
    emit modifiedChanged();
    return SaveResult::Ok;
}

QString DocumentTab::fileName() const {
    return path_.isEmpty() ? tr("untitled") : QFileInfo(path_).fileName();
}

bool DocumentTab::isPristine() const {
    return path_.isEmpty() && !isModified() && editor_->send(SCI_GETLENGTH) == 0;
}

bool DocumentTab::isModified() const {
    return formatDirty_ || editor_->isModified();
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
