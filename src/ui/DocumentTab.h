// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QDateTime>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>

#include "core/HexTools.h"
#include "core/ByteBuffer.h"
#include "core/LanguageRegistry.h"
#include "core/Settings.h"
#include "core/TextFile.h"
#include "fs/FileSystem.h"

class ChangeMarkers;
class ConflictMarkers;
class EditorView;
class HexEditor;
class LargeTextView;
class ImagePreview;
namespace plumacode::pdf {
class View;
}
class InfoBar;
class MarkdownTarget;
class TextTarget;
namespace plumamd {
class MarkdownView;
}
class QProgressBar;
namespace Scintilla {
class ILoader;
}
class QTimer;

// One open document: the editor widget plus what the editor does not know about the file
// (path, encoding, BOM and line endings, state on disk). The editor buffer is always UTF-8
// with '\n'; the file's format is applied when saving, so an untouched file is saved byte for
// byte (F-03).
class DocumentTab : public QWidget {
    Q_OBJECT

public:
    enum class LoadResult { Ok, Loading, Binary, InvalidEncoding, Error };
    // Saving: a file on a server is being written; saveFinished() follows.
    enum class SaveResult { Ok, Unencodable, Error, Busy, Saving };
    enum class DiskState { Unchanged, Changed, Deleted };

    // What the file looked like on disk when it was last loaded or saved (F-05).
    using DiskStamp = plumacode::FileInfo;

    explicit DocumentTab(QWidget* parent = nullptr);
    ~DocumentTab() override;

    // G-03: another view of `document` (for another group). It shares the text, the undo history
    // and the file (path, format, state on disk, saving) with it, and has its own caret,
    // selection, scrolling and folding. What concerns the file goes to the document. Only a
    // document in the code editor has views (canHaveViews()).
    static DocumentTab* viewOf(DocumentTab* document, QWidget* parent = nullptr);
    bool isView() const { return primary_ != nullptr; }
    // The document a view shows; the tab itself if it is not a view.
    DocumentTab* document() { return primary_ ? primary_.data() : this; }
    const DocumentTab* document() const { return primary_ ? primary_.data() : this; }
    // The views of this document.
    QList<DocumentTab*> views() const;
    bool canHaveViews() const { return !isView() && !markdownActive_ && !largeActive_; }  // JS-05: one large file view
    // G-10: a read-only preview of a Markdown `document`, for the group beside it: it follows
    // the text as it is typed and the caret. It is not one of views().
    static DocumentTab* previewOf(DocumentTab* document, QWidget* parent = nullptr);
    bool isPreview() const { return preview_; }
    QList<DocumentTab*> previews() const;
    // A view about to be deleted stops counting as one of its document's views.
    void detachView();

    // Loads `path`. Binary files open in the hex editor (HX-02), unless `allowBinary`: then
    // they are loaded as text, verbatim (F-10). With `encoding`, the file is decoded as that encoding instead of
    // detecting it. Files of backgroundLoadThreshold() bytes or more load on another thread
    // (F-04): the result is then Loading, and loadFinished() follows. The document only
    // changes when loading succeeds.
    LoadResult load(const QString& path, QString* error = nullptr, bool allowBinary = false,
                    std::optional<plumacode::Encoding> encoding = std::nullopt);
    // Loads the file again as it was opened (same forced encoding or binary mode), keeping
    // the caret line and scroll position.
    LoadResult reload(QString* error = nullptr);
    // JS-04: a local file in the hex editor, read as it is shown (little memory, any size).
    LoadResult loadInHex(const QString& path, QString* error = nullptr);
    // JS-04: about how much memory the code editor takes for this local text file (its text
    // and styles, a byte each, and its lines, counted in its first MB); 0 for a binary one.
    static qint64 editorMemoryFor(const QString& path);
    // The size of content(), without copying it.
    qint64 contentSize() const;
    bool isLoading() const { return document()->job_ != nullptr; }
    // Fraction of the file read so far, while loading.
    double loadProgress() const;
    static qint64 backgroundLoadThreshold();
    static void setBackgroundLoadThreshold(qint64 bytes);  // tests

    // Starts an empty document; `path` (may be empty) is where it will be saved.
    void startNew(const QString& path = {});
    // HX-28: a new document in hex with these bytes, as unsaved changes.
    void startNewHex(const QByteArray& bytes);
    // Shows recovered unsaved text (NF-05). The document stays modified until it is saved.
    // With `hex`, `utf8` are the bytes of the hex editor (HX-10).
    void restore(const QString& path, const plumacode::TextFormat& format, const QString& language,
                 const QByteArray& utf8, const DiskStamp& stamp, bool hex = false);
    // UH-01: what undo goes back through, kept with the session (hot exit) as Sublime Text
    // does: the code editor's undo history and, JS-06, the other view's text that undo goes
    // back to across views. The large file view's own edits are not kept.
    struct History {
        QByteArray undo;  // EditorView::undoHistory(); its save point only if it is the file's
        enum class Behind { None, LargeInMemory, LargeFile, Editor };
        Behind behind = Behind::None;
        QByteArray behindText;  // LargeInMemory, Editor
        QByteArray behindUndo;  // Editor
        bool editorSaved = false;  // the code editor's save point (its text, with no history) is the file's
        bool isEmpty() const { return undo.isEmpty() && behind == Behind::None; }
    };
    static constexpr qint64 kHistoryLimit = qint64(256) << 20;
    History history() const;
    // After restore() or a load of the same file: gives `history` back. `stamp` is the file's
    // when the history was taken: a text read from a file that changed since gets none, and a
    // restored text loses the save point.
    void restoreHistory(const History& history, const DiskStamp& stamp);
    // Writes the document atomically and makes `path` its file. A file on a server is written
    // in the background (Saving), and only if it has not changed there since it was opened,
    // unless `overwrite`: saveFinished() says how it went (Conflict if it had changed).
    SaveResult save(const QString& path, QString* error = nullptr, bool overwrite = false);
    bool isSaving() const { return document()->saving_; }
    // A file of a server that could not be reached: it loads when the connection is back.
    bool isWaitingForServer() const { return document()->waiting_; }

    QString path() const { return document()->path_; }
    // FT-01: its file was renamed or moved to `to` (in the file tree): the same file, under
    // another name. Its language follows the new name unless one was chosen by hand.
    void moved(const QString& to);
    // The file being loaded in the background, if any (it becomes path() when it finishes).
    QString loadingPath() const { return document()->loadingPath_; }
    bool isUntitled() const { return document()->path_.isEmpty(); }
    QString fileName() const;
    // The name an untitled document shows instead of "untitled" (a comparison's original, the
    // theme sample); kept by every update of the tab titles.
    void setUntitledName(const QString& name) { untitledName_ = name; }
    // An untitled, empty and unmodified document, which opening a file replaces.
    bool isPristine() const;
    bool isModified() const;
    // C-05: never editable (the default settings), whatever it loads.
    void setLocked(bool locked);
    bool isLocked() const { return locked_; }

    // F-05: compares the file on disk with the stamp of the last load or save. Files on a
    // server are compared by the other one, which answers when the server does (and not at all
    // while it cannot).
    DiskState checkDisk() const;
    void checkDisk(std::function<void(DiskState state)> done);
    // Takes the current file on disk as the reference ("Keep Mine").
    void acknowledgeDisk();
    // A document whose file was deleted counts as modified: closing it asks to save it.
    void setMissingOnDisk(bool missing);
    bool isMissingOnDisk() const { return document()->missing_; }
    DiskStamp diskStamp() const { return document()->stamp_; }

    const plumacode::TextFormat& format() const { return document()->format_; }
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

    // DG-01: the change marks of the document (also for its views).
    ChangeMarkers* changeMarkers() const { return document()->changes_; }
    // GT-40: the conflicts in this view's text.
    ConflictMarkers* conflictMarkers() const { return conflicts_; }

    // NF-07: the name screen readers give the text views (the tab's title).
    void setAccessibleTitle(const QString& title);

    // The code editor. A Markdown document shown in the Markdown view keeps it empty: read
    // the text with content(), and edit through textTarget().
    EditorView* editor() const { return editor_; }
    // The document's text as UTF-8 with '\n', from whichever view shows it.
    QByteArray content() const;
    // JS-06: the text of a large file view that holds it in memory, not in a file (a minified
    // text, or one restored from the session): kept by the session and the recovery copies like
    // the code editor's. nullopt otherwise.
    std::optional<QByteArray> largeTextInMemory() const;
    bool holdsLargeTextInMemory() const;
    // The view that has the text, for find and go to line.
    TextTarget* textTarget() const;
    QWidget* activeView() const;
    int caretLine() const;
    int caretColumn() const;
    qsizetype selectedCharacters() const;
    // MA-01: the selected text, piece by piece (each selection, each line), in the code editor
    // and the Markdown view; nothing elsewhere or above `limit` characters.
    QStringList selectedTextPieces(qsizetype limit) const;
    void setZoom(int zoom);
    void setWordWrap(bool on);
    bool wordWrap() const;
    // MD-18: the Markdown preview's colours, light or dark whatever the theme says; none: the
    // theme's. And whether they are dark now.
    void setMarkdownDark(std::optional<bool> dark);
    bool markdownIsDark() const;

    // Markdown (MD-06). Markdown files of up to markdownSizeLimit() bytes open in the live
    // preview; larger ones in the code editor, with a notice (MD-NF-6).
    bool isMarkdownView() const { return markdownActive_; }
    // The document is Markdown, in whichever view.
    bool isMarkdown() const;
    plumamd::MarkdownView* markdownView() const { return markdownActive_ ? markdown_ : nullptr; }
    bool markdownSourceMode() const;
    void setMarkdownSourceMode(bool source);
    // Cmd/Ctrl+E: in the Markdown view, live preview <-> source; in the code editor, a
    // Markdown document moves to the Markdown view. False if neither applies. A document over
    // markdownSizeLimit() moves only `evenIfLarge` (MD-NF-6: the user asked for it).
    bool toggleMarkdownMode(bool evenIfLarge = false);
    static qint64 markdownSizeLimit();
    static void setMarkdownSizeLimit(qint64 bytes);  // tests
    InfoBar* infoBar() const { return infoBar_; }

    // JS-03: the JSON document formatted (a value per line, indented as the document is) or
    // minified, on another thread; read-only meanwhile, with its progress and Cancel in the
    // info bar. One undo step takes it back. Refused (said in the info bar) when the brackets
    // do not pair. A JSON file opened with a line of over jsonLongLine() bytes offers it.
    void reformatJson(bool minify);
    bool isReformatting() const { return document()->reformat_ != nullptr; }
    void cancelReformat();
    // JS-06: undo at the start of the code editor's history, when its text came from the large
    // file view (formatted there): back to the large view. False if there was nothing to go back to.
    bool undoIntoLarge();
    // Loads the file in the code editor, long lines and all (asked for: not in the large view).
    LoadResult openInCodeEditor(QString* error = nullptr);
    // The longest line the code editor is given (longer ones go to the large file view).
    static qint64 jsonLongLine();
    static void setJsonLongLine(qint64 bytes);  // tests

    // HX-09: the hex editor, in place of the code editor or the Markdown view. A binary file
    // opens in it; any document goes there and back with toggleHexMode(), keeping its unsaved
    // changes (the text as the file would have it; and back, decoded as when opening).
    bool isHexView() const { return document()->hexActive_; }
    HexEditor* hexEditor() const { return document()->hexActive_ ? document()->hex_ : nullptr; }
    // JS-05: a local file in the view for files too large for the code editor, read as it is
    // shown; saved a block at a time. No recovery copy is kept of it.
    LoadResult loadInLargeView(const QString& path, QString* error = nullptr);
    bool isLargeView() const { return document()->largeActive_; }
    LargeTextView* largeView() const { return document()->largeActive_ ? document()->large_ : nullptr; }
    bool toggleHexMode(QString* error = nullptr);
    // LV-01: the code editor or the large file view, as the status bar's switch chooses. Why
    // the document cannot change view now ("" when it can).
    QString viewSwitchBlocked() const;
    // LV-02: the longest line the code editor would be given, when it is too long for it (over
    // jsonLongLine()); 0 otherwise.
    qint64 longLineForEditor() const;
    // LV-01, LV-02: to the other view, keeping the caret, the selection and the unsaved changes;
    // undo at the start goes back to the view it came from. A file not changed is read again
    // from the disk instead.
    bool showInLargeView(QString* error = nullptr);
    bool showInCodeEditor(QString* error = nullptr);
    // HX-21: binary files on servers larger than this open in the hex editor read as shown,
    // instead of downloaded whole (64 MB; tests make it smaller).
    static qint64 serverHexLimit();
    static void setServerHexLimit(qint64 bytes);

    // HX-11: whether the hex editor shows the data inspector.
    void setHexInspectorVisible(bool visible);
    // HX-18.
    void setHexDisplay(const plumacode::hextools::Display& display);
    // IM-01: an image file (SVG, PNG, JPEG…) in the preview, over the code editor (SVG) or the
    // hex editor (the rest), which keep the document. Image files open in it (setting
    // "imagePreview"); toggleImagePreview() goes to the code and back. The preview follows the
    // text as it changes.
    bool isImage() const;
    bool isImagePreview() const { return imageActive_; }
    ImagePreview* imagePreview() const { return imageActive_ && !pdfShown_ ? image_ : nullptr; }
    // PDF-01: a PDF is previewed the same way, drawn by LaminaPDF.
    bool isPdf() const;
    plumacode::pdf::View* pdfView() const { return imageActive_ && pdfShown_ ? pdf_ : nullptr; }
    bool toggleImagePreview();

    // Widget that receives drops and the first paint.
    QWidget* viewport() const;

signals:
    // PDF-01: "Open in New Tab" in the PDF's side panel: text for a new document.
    void openTextRequested(const QString& text, const QString& suffix);
    void modifiedChanged();
    void formatChanged();
    void caretMoved();
    void contentChanged();
    // After a background load (LoadResult::Loading).
    void loadFinished(bool ok, const QString& error);
    // After SaveResult::Saving.
    void saveFinished(const QString& path, const plumacode::FileResult& result);
    // Cmd/Ctrl+click on a link in the Markdown view (MD-08).
    void linkActivated(const QString& url);
    // MD-07: "Always Load Remote Images" on a remote image's placeholder.
    void remoteImagesAlwaysRequested();
    // TB-09: the Markdown view asked for every table to wrap its cells (or not).
    void tablesWrapByDefaultRequested(bool on);
    // MD-18: the preview's light/dark button was clicked.
    void markdownAppearanceToggleRequested();
    // The code editor was given another Scintilla document (a file was loaded): views follow.
    void documentReplaced();

private:
    struct LoadJob;
    struct ViewState {
        qint64 caretLine = 0;
        qint64 firstVisibleLine = 0;
    };

    using Decode = std::function<std::optional<plumacode::TextFormat>(
        Scintilla::ILoader* loader, const std::function<bool(qsizetype consumed)>& keepGoing, QString& error)>;

    LoadResult loadRemote(const QString& absolute, bool allowBinary, std::optional<plumacode::Encoding> encoding);
    // loadRemote() once the bytes are here: as text, Markdown or hex.
    void remoteBytesRead(const std::shared_ptr<LoadJob>& job, const QString& absolute, bool allowBinary,
                         std::optional<plumacode::Encoding> encoding, const std::optional<ViewState>& view, QByteArray bytes,
                         const plumacode::FileInfo& info);
    void remoteReadFailed(const plumacode::FileResult& result, const QString& absolute, bool allowBinary,
                          std::optional<plumacode::Encoding> encoding);
    // HX-21: a large binary file on a server in the hex editor, read as it is shown; `first` are
    // its first bytes. And the rest of it, read whole, then `then`.
    LoadResult loadServerHex(const QString& absolute, const plumacode::FileInfo& info, QByteArray first, QString& message);
    void readRestFromServer(std::function<void()> then);
    // Reloads a file on a server in the hex editor: read as shown if large.
    void reloadRemoteHex(const QString& absolute);
    void waitForServer(const QString& absolute, bool allowBinary, std::optional<plumacode::Encoding> encoding);
    LoadResult loadMarkdown(const QString& absolute, const QByteArray& bytes, std::optional<plumacode::Encoding> encoding,
                            const DiskStamp& stamp, std::optional<ViewState> view, QString& message);
    std::optional<ViewState> viewFor(const QString& absolute) const;
    std::shared_ptr<LoadJob> beginLoading(const QString& absolute, qint64 total);
    void endLoading();
    void decodeInBackground(const std::shared_ptr<LoadJob>& job, Scintilla::ILoader* loader, const QString& absolute,
                            const DiskStamp& stamp, std::optional<ViewState> view, Decode decode);
    void finishLoad(const QString& path, const plumacode::TextFormat& format, void* document,
                    const DiskStamp& stamp, std::optional<ViewState> view);
    void cancelLoad();
    void saveRemote(const QString& absolute, const QByteArray& bytes, const std::optional<DiskStamp>& expected);
    void written(const QString& absolute, const DiskStamp& stamp);
    QString markdownBase() const;
    DiskState compare(const DiskStamp& now) const;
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

    void shareDocument();  // a view takes its document's Scintilla document
    // HX-09.
    LoadResult loadHex(const QString& absolute, std::optional<QByteArray> bytes, const DiskStamp& stamp, QString& message);
    LoadResult loadHexBuffer(const QString& absolute, plumacode::ByteBuffer buffer, const DiskStamp& stamp);
    void showHex(plumacode::ByteBuffer buffer);
    void leaveHex();
    void applyHexAppearance();
    void leaveLarge(bool close = true);
    void applyLargeAppearance();
    // JS-06: lines too long for the code editor (Scintilla lays a line out whole at each key)
    // are shown in the large file view, which lays out only what is on screen.
    void ensureLarge();
    void showLarge();
    void showBytesInLarge(const QByteArray& bytes, std::function<void()> undo);
    void backFromLarge();
    void dropLargeHistory();
    void noticeLongLine(qint64 longest);
    void reformatDone(bool minify, bool fromLarge, const std::optional<QByteArray>& text, const QString& error, qint64 longest);
    // IM-01. The widget the preview covers: the code editor, the Markdown view or the hex editor.
    QWidget* codeWidget() const;
    void showImage();
    void leaveImage();
    void refreshImage();
    void refreshPdf();
    void applyImageAppearance();
    // After a file is loaded: the preview if it was shown (the same file) or if it is wanted.
    bool wantsImage(const QString& path, bool samePath) const;
    void endImageLoad(bool image);
    // The text as the file has it (the saved bytes); nullopt if the encoding cannot hold it.
    std::optional<QByteArray> encodedText(QString* error) const;

    EditorView* editor_ = nullptr;
    QPointer<DocumentTab> primary_;      // G-03: the document this tab is a view of
    ChangeMarkers* changes_ = nullptr;   // DG-01, the document's (not a view's)
    ConflictMarkers* conflicts_ = nullptr;  // GT-40, this view's
    qint64 announcedLine_ = -1;          // DG-09: the line whose change was last told
    QList<QPointer<DocumentTab>> views_;  // and the views of this one
    QList<QPointer<DocumentTab>> previews_;  // G-10
    bool preview_ = false;
    QTimer* previewTimer_ = nullptr;
    void refreshPreview();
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
    bool saving_ = false;       // being written to a server
    bool saveFailed_ = false;   // the last write to a server failed: the text is not there
    bool waiting_ = false;      // waitForServer()
    bool locked_ = false;       // setLocked()
    DiskStamp stamp_;
    std::shared_ptr<LoadJob> job_;
    std::shared_ptr<LoadJob> reformat_;  // JS-03
    void offerJsonFormat();
    plumamd::MarkdownView* markdown_ = nullptr;  // created for the first Markdown document
    QString accessibleTitle_;
    QString untitledName_;
    std::unique_ptr<MarkdownTarget> markdownTarget_;
    bool markdownActive_ = false;
    HexEditor* hex_ = nullptr;  // created for the first hex document
    LargeTextView* large_ = nullptr;  // JS-05, created for the first large file
    bool largeActive_ = false;
    bool hexActive_ = false;
    bool hexInspector_ = true;
    ImagePreview* image_ = nullptr;  // IM-01, created for the first image
    plumacode::pdf::View* pdf_ = nullptr;  // PDF-01, created for the first PDF
    bool pdfShown_ = false;                // the preview shown is pdf_, not image_
    QWidget* previewWidget() const;
    bool imageActive_ = false;
    QTimer* imageTimer_ = nullptr;
    // HX-21: reading the rest of a file on a server, and what waits for it.
    bool readingRest_ = false;
    QList<std::function<void()>> afterRest_;
    quint64 hexGeneration_ = 0;  // a new buffer: replies for the old one are dropped
    plumacode::hextools::Display hexDisplay_;
    bool viewDirty_ = false;  // the text moved between views with unsaved changes
    // JS-06
    QString keepInEditorPath_;      // opened in the code editor anyway, long lines and all
    bool largeFromEditor_ = false;  // the large view shows the editor's text reformatted: undo goes back to it
    bool largeDirty_ = false;       // the large view's text, held in memory, is not saved
    bool largeBehind_ = false;      // the editor's text came from the large view: undo at its start goes back
    bool savedSinceSwitch_ = false; // saved since the text moved between the two
    plumacode::Settings settings_ = plumacode::Settings::defaults();
    plumacode::Theme theme_;
    std::optional<bool> markdownDark_;  // MD-18
    int zoom_ = 0;
    bool indentUsingSpaces_ = true;
    int tabSize_ = 4;
    bool detectIndentation_ = true;
};
