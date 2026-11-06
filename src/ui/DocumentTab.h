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
class MarkdownTarget;
class TextTarget;
namespace plumamd {
class MarkdownView;
}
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

    // The code editor. A Markdown document shown in the Markdown view keeps it empty: read
    // the text with content(), and edit through textTarget().
    EditorView* editor() const { return editor_; }
    // The document's text as UTF-8 with '\n', from whichever view shows it.
    QByteArray content() const;
    // The view that has the text, for find and go to line.
    TextTarget* textTarget() const;
    QWidget* activeView() const;
    int caretLine() const;
    int caretColumn() const;
    qsizetype selectedCharacters() const;
    void setZoom(int zoom);

    // Markdown (MD-06). Markdown files of up to markdownSizeLimit() bytes open in the live
    // preview; larger ones in the code editor, with a notice (MD-NF-6).
    bool isMarkdownView() const { return markdownActive_; }
    plumamd::MarkdownView* markdownView() const { return markdownActive_ ? markdown_ : nullptr; }
    bool markdownSourceMode() const;
    void setMarkdownSourceMode(bool source);
    // Cmd/Ctrl+E: in the Markdown view, live preview <-> source; in the code editor, a
    // Markdown document moves to the Markdown view. False if neither applies.
    bool toggleMarkdownMode();
    static qint64 markdownSizeLimit();
    static void setMarkdownSizeLimit(qint64 bytes);  // tests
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
    // Cmd/Ctrl+click on a link in the Markdown view (MD-08).
    void linkActivated(const QString& url);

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
    bool wantsMarkdownView(qint64 size) const;
    void ensureMarkdownView();
    // Shows the Markdown view with `text`, or the code editor with the Markdown view's text.
    void showMarkdown(const QString& text);
    void showCode(const QByteArray& utf8);
    void applyMarkdownAppearance();
    void noticeLargeMarkdown(qint64 size);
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
    plumamd::MarkdownView* markdown_ = nullptr;  // created for the first Markdown document
    std::unique_ptr<MarkdownTarget> markdownTarget_;
    bool markdownActive_ = false;
    bool viewDirty_ = false;  // the text moved between views with unsaved changes
    plumacode::Settings settings_ = plumacode::Settings::defaults();
    plumacode::Theme theme_;
    int zoom_ = 0;
    bool indentUsingSpaces_ = true;
    int tabSize_ = 4;
    bool detectIndentation_ = true;
};
