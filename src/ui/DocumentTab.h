// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#pragma once

#include <QDateTime>
#include <QString>
#include <QWidget>

#include <memory>
#include <optional>

#include "core/LanguageRegistry.h"
#include "core/Settings.h"
#include "core/TextFile.h"

class EditorView;
class InfoBar;
class QProgressBar;
class QTimer;

// One open document: the editor widget plus what the editor does not know about the file
// (path, encoding, BOM and line endings, state on disk). The editor buffer is always UTF-8
// with '\n'; the file's format is applied when saving, so an untouched file is saved byte for
// byte (F-03).
class DocumentTab : public QWidget {
    Q_OBJECT

public:
    enum class LoadResult { Ok, Loading, Binary, InvalidEncoding, Error };
    enum class SaveResult { Ok, Unencodable, Error, Busy };
    enum class DiskState { Unchanged, Changed, Deleted };

    // What the file looked like on disk when it was last loaded or saved (F-05).
    struct DiskStamp {
        bool exists = false;
        qint64 size = -1;
        QDateTime modified;
        static DiskStamp of(const QString& path);
        bool operator==(const DiskStamp&) const = default;
    };

    explicit DocumentTab(QWidget* parent = nullptr);
    ~DocumentTab() override;

    // Loads `path`. Binary files are refused unless `allowBinary` (F-10); with it they are
    // loaded verbatim. With `encoding`, the file is decoded as that encoding instead of
    // detecting it. Files of backgroundLoadThreshold() bytes or more load on another thread
    // (F-04): the result is then Loading, and loadFinished() follows. The document only
    // changes when loading succeeds.
    LoadResult load(const QString& path, QString* error = nullptr, bool allowBinary = false,
                    std::optional<plumacode::Encoding> encoding = std::nullopt);
    // Loads the file again as it was opened (same forced encoding or binary mode), keeping
    // the caret line and scroll position.
    LoadResult reload(QString* error = nullptr);
    bool isLoading() const { return job_ != nullptr; }
    // Fraction of the file read so far, while loading.
    double loadProgress() const;
    static qint64 backgroundLoadThreshold();
    static void setBackgroundLoadThreshold(qint64 bytes);  // tests

    // Starts an empty document; `path` (may be empty) is where it will be saved.
    void startNew(const QString& path = {});
    // Shows recovered unsaved text (NF-05). The document stays modified until it is saved.
    void restore(const QString& path, const plumacode::TextFormat& format, const QString& language,
                 const QByteArray& utf8, const DiskStamp& stamp);
    // Writes the document atomically and makes `path` its file.
    SaveResult save(const QString& path, QString* error = nullptr);

    QString path() const { return path_; }
    // The file being loaded in the background, if any (it becomes path() when it finishes).
    QString loadingPath() const { return loadingPath_; }
    bool isUntitled() const { return path_.isEmpty(); }
    QString fileName() const;
    // An untitled, empty and unmodified document, which opening a file replaces.
    bool isPristine() const;
    bool isModified() const;

    // F-05: compares the file on disk with the stamp of the last load or save.
    DiskState checkDisk() const;
    // Takes the current file on disk as the reference ("Keep Mine").
    void acknowledgeDisk();
    // A document whose file was deleted counts as modified: closing it asks to save it.
    void setMissingOnDisk(bool missing);
    bool isMissingOnDisk() const { return missing_; }
    DiskStamp diskStamp() const { return stamp_; }

    const plumacode::TextFormat& format() const { return format_; }
    // Both mark the document modified: the file changes when it is saved.
    void setEncoding(plumacode::Encoding encoding);
    void setLineEnding(plumacode::LineEnding ending);
    // True if the text can be saved in the current encoding.
    bool canEncode() const;

    const Language& language() const;
    void setLanguage(const Language& language);

    // Settings (C-01): colours, font and zoom apply at once; the indentation settings apply to
    // documents created or opened from now on.
    void applySettings(const plumacode::Settings& settings, const plumacode::Theme& theme, int zoom);

    EditorView* editor() const { return editor_; }
    InfoBar* infoBar() const { return infoBar_; }
    // Widget that receives drops and the first paint.
    QWidget* viewport() const;

signals:
    void modifiedChanged();
    void formatChanged();
    void caretMoved();
    void contentChanged();
    // After a background load (LoadResult::Loading).
    void loadFinished(bool ok, const QString& error);

private:
    struct LoadJob;
    struct ViewState {
        qint64 caretLine = 0;
        qint64 firstVisibleLine = 0;
    };

    void finishLoad(const QString& path, const plumacode::TextFormat& format, void* document,
                    const DiskStamp& stamp, std::optional<ViewState> view);
    void cancelLoad();
    void setFormatDirty(bool dirty);
    void setReadOnly(bool readOnly);
    QByteArrayView firstLine() const;
    // The indentation of a document that does not tell (or of every one, without detection).
    void applyIndentation(bool detect);

    EditorView* editor_ = nullptr;
    InfoBar* infoBar_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QTimer* progressTimer_ = nullptr;
    QString path_;
    QString loadingPath_;
    plumacode::TextFormat format_;
    std::optional<plumacode::Encoding> forcedEncoding_;  // how the file was opened, for reload()
    bool verbatim_ = false;
    bool formatDirty_ = false;  // encoding or line endings changed since the last save
    bool recovered_ = false;    // shows recovered text that is not in the file
    bool missing_ = false;      // the file was deleted from disk
    DiskStamp stamp_;
    std::shared_ptr<LoadJob> job_;
    bool indentUsingSpaces_ = true;
    int tabSize_ = 4;
    bool detectIndentation_ = true;
};
