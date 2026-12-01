// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// HX-07, HX-08: the hex view with its bar below, which finds bytes (as hex digits or as text)
// and goes to an offset (hexadecimal with 0x, decimal, or +/- from the caret).
// HX-11: the data inspector at its right. HX-13..HX-15: the tools on the selected bytes:
// checksums, fill, insert, XOR/AND/OR/add/subtract, reverse and swap, copy as code.
// HX-19: find as text, as hex digits with wildcards ("4D ?? 90") or as a number; find all,
// with a list of the matches; replace one or all. HX-17: bookmarks, listed beside the
// inspector, added from a bar with their note and colour. HX-20: the entropy map beside the
// view, byte statistics with a histogram, and the strings in the file. HX-16: the file's
// structure (PNG, ZIP, ELF, PE, Mach-O) in a tree, its parts tinted on the bytes.

#pragma once

#include <QDialog>
#include <functional>
#include <QPointer>
#include <QWidget>

#include "core/HexCodecs.h"
#include "core/HexPatches.h"
#include "core/HexRecords.h"
#include "core/HexTemplates.h"
#include "core/HexYara.h"
#include "core/HexTools.h"

class HexInspector;
class HexDisassembly;
class HexMinimap;
class HexPicture;
class QSpinBox;
class QTimer;
class HexView;
class QComboBox;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

class HexEditor : public QWidget {
    Q_OBJECT

public:
    explicit HexEditor(QWidget* parent = nullptr);

    HexView* view() const { return view_; }

    // Find (HX-07): the bar with the selected bytes, if any, as the pattern.
    void openFind();
    // HX-19: the bar with its row to replace.
    void openReplace();
    // Finds the bar's pattern again; false when there is none or nothing matches.
    bool findNext(bool forward = true);
    // HX-19: the selected match becomes the replacement, and the next one is found; else only
    // finds. True when it replaced.
    bool replaceNext();
    // All the matches replaced, as one undo step; how many.
    int replaceAll();
    // All the matches (the first 10,000), listed below the bar; how many.
    int findAll();

    // What the bar finds: as text (in the text column's encoding), hex digits with "?" for
    // any digit, or a number of one of the inspector's types.
    enum class FindMode { Text = -1, Hex = -2 };  // else a plumacode::hextools::Value
    void setFindMode(int mode);
    int findMode() const;
    // HX-08.
    void openGoTo();
    // HX-26: the same bar, asking for the base address.
    void openBaseAddress();
    // Goes to where the `width`-byte value at the caret points (in the inspector's byte order,
    // less the base address), remembering where it was; false (with a message) when it is not
    // in the file.
    bool followPointer(int width);
    void closeBar();
    bool isBarOpen() const;

    // HX-11. The side panel, with the inspector and the bookmarks (HX-17).
    HexInspector* inspector() const { return inspector_; }
    QTabWidget* sidePanel() const { return side_; }
    void setInspectorVisible(bool visible);
    bool isInspectorVisible() const;

    // HX-14: the bar that asks for the pattern (and, to insert, how many bytes).
    enum class BytesTool { Fill, Insert, Xor, And, Or, Add, Subtract };
    void openBytesBar(BytesTool tool);
    // Apply what the bar says; false (and the bar says why) when it cannot.
    bool applyBytesBar();
    // The tools themselves, on the selection (insert: at the caret). False, with a message,
    // when there is no selection or nothing to do.
    bool fillSelection(const QByteArray& pattern);
    bool insertBytes(qint64 count, const QByteArray& pattern);
    bool applyOperation(plumacode::hextools::Operation operation, const QByteArray& operand);
    bool reverseSelection();
    bool swapSelection(int width);
    // HX-17: the bar to bookmark the selection (or the byte at the caret) with a note.
    void openBookmarkBar();
    // Adds it; false when there is nothing to mark.
    bool addBookmark(const QString& note, int colour);
    QTreeWidget* bookmarkList() const { return bookmarkList_; }
    QLineEdit* bookmarkNoteField() const { return bookmarkNote_; }
    QComboBox* bookmarkColourBox() const { return bookmarkColour_; }

    // HX-20.
    HexMinimap* minimap() const { return minimap_; }
    void setMinimapVisible(bool visible);
    // The histogram of the selection (or the whole file), with progress for large ranges, in
    // a window with its entropy.
    void showStatistics();
    QDialog* statisticsDialog() const { return statisticsDialog_; }
    // The strings in the selection (or the whole file), listed in the side panel's Strings tab;
    // how many.
    int extractStrings();
    void showStrings();
    QTreeWidget* stringList() const { return stringList_; }
    QSpinBox* stringMinimum() const { return stringMinimum_; }
    QCheckBox* stringUtf16() const { return stringUtf16_; }

    // HX-27: YARA rules run over the selection (or the file, up to 64 MB); nullopt with a
    // message when the rules do not compile. Their matches as bookmarks (those of rules that
    // match; a colour per rule); how many. And the window with the rules and the results.
    std::optional<std::vector<plumacode::yara::RuleResult>> runYara(const QString& rules);
    int bookmarkYara(const std::vector<plumacode::yara::RuleResult>& results);
    void showYara();
    QDialog* yaraDialog() const { return yaraDialog_; }
    // HX-24: the Disassembly tab, from the selection or the caret (at the start of an
    // executable, from its entry point).
    void showDisassembly();
    HexDisassembly* disassembly() const { return disassembly_; }
    // HX-31: the bytes as an image, in the side panel (from the selection, else the start).
    void showPicture();
    HexPicture* picture() const { return picture_; }

    // HX-21: what the notice above a file on a server read as shown says (the reading's progress).
    void setServerProgress(const QString& text);
    QWidget* serverNotice() const { return serverNotice_; }

    // HX-23: templates of one's own (.hexstruct): those in the folders the window names in
    // this property (its settings' templates folder, the open folder's .plumacode/templates),
    // listed under Format; useTemplate() reads the bytes with any one, and keeps it listed.
    static constexpr const char* kTemplateFoldersProperty = "plumacodeTemplateFolders";
    QStringList templateFolders() const;
    void refreshTemplates();
    bool useTemplate(const QString& path);

    // HX-16: the Structure tab, read again; how many parts it found at the top.
    void showStructure();
    int readStructure();
    QTreeWidget* structureTree() const { return structureTree_; }
    // -1: the format the file's first bytes say; else a plumacode::templates::Format.
    QComboBox* structureFormat() const { return structureFormat_; }
    QCheckBox* structureColours() const { return structureColours_; }
    QLabel* structureMessage() const { return structureMessage_; }

    // HX-28: the selection (or the whole file) decompressed or decoded (`decode`), or
    // compressed or encoded; nullopt (with a message) when it is not that or too large. No
    // codec: the one the first bytes say.
    std::optional<QByteArray> convert(std::optional<plumacode::codecs::Codec> codec, bool decode,
                                      plumacode::codecs::Codec* used = nullptr);
    // HX-29: keys found in the selection (or the file): single-byte ones with the most text
    // when `plaintext` is empty, else those under which it appears; lined up with the file's
    // start. And the selection (or the file) XORed with one, as one undo step.
    std::vector<plumacode::hextools::XorKey> findXorKeys(const QByteArray& plaintext, int maxLength = 16);
    bool applyXorKey(const QByteArray& key);
    void showXorKeys();
    QDialog* xorDialog() const { return xorDialog_; }
    // HX-33: a file's bytes in place of the selection or at the caret; the selection to a
    // file; the changes since opening to an IPS or BPS patch; a patch applied, as one undo
    // step. False with a message when they cannot.
    bool insertFile(const QString& path);
    bool saveSelection(const QString& path);
    bool exportPatch(const QString& path, plumacode::patches::Format format);
    bool applyPatch(const QString& path);
    // HX-32: where an Intel HEX or S-record file the bytes came from was (exporting goes there
    // by default, and keeps its start address), and the bytes written as one at the base address.
    void setRecordsSource(const QString& path, plumacode::records::Format format, std::optional<quint64> start);
    QString recordsPath() const { return recordsPath_; }
    plumacode::records::Format recordsFormat() const { return recordsFormat_; }
    bool exportRecords(const QString& path, plumacode::records::Format format);
    // HX-34: a .tbl character table for the text column; relative search, and the table one of
    // its matches gives.
    bool loadCharTable(const QString& path);
    std::optional<std::vector<plumacode::hextools::RelativeMatch>> relativeSearch(const QString& text, qint64 limit = 1000);
    bool useRelativeTable(const QString& text, int shift);
    void showRelativeSearch();
    QDialog* relativeDialog() const { return relativeDialog_; }

    // HX-15: the selection to the clipboard as code.
    bool copyAs(plumacode::hextools::CodeFormat format);
    // HX-13: the checksums of the selection, else of the whole file, in a window; with a
    // progress dialog for large ranges. Nullopt when cancelled.
    std::optional<std::vector<QString>> checksums(qint64 start, qint64 end);
    void showChecksums();
    QDialog* checksumsDialog() const { return checksumsDialog_; }

    // "0x1F", "1f h", "31", "+16", "-0x10": the offset, from `caret` for + and -. HX-26: with a
    // base address, a number without a sign is an address (nullopt below the base).
    static std::optional<qint64> parseOffset(const QString& text, qint64 caret, quint64 base = 0);
    // The pattern of the find field (nullopt when it is not one), and of the replace field.
    std::optional<plumacode::hextools::BytePattern> pattern() const;
    std::optional<QByteArray> replacement() const;

    QLineEdit* findField() const { return findField_; }
    QLineEdit* goToField() const { return goToField_; }
    QComboBox* modeBox() const { return mode_; }
    QCheckBox* bigEndianBox() const { return bigEndian_; }
    QLineEdit* replaceField() const { return replaceField_; }
    QTreeWidget* results() const { return results_; }
    QLabel* message() const { return message_; }
    QComboBox* bytesToolBox() const { return bytesTool_; }
    QLineEdit* bytesPatternField() const { return bytesPattern_; }
    QLineEdit* bytesCountField() const { return bytesCount_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void goTo();
    void say(const QString& text);
    // "0x" + the offset as the view writes it, or the decimal one alone.
    QString offsetLabel(const QString& offset) const;
    void relabelOffsets();
    // HX-21: true (and `retry` once the whole file is read) for a file on a server not all here.
    bool needsAll(std::function<void()> retry);
    void modeChanged();
    // Why the find field is not a pattern, said below the bar.
    void explainPattern();
    // The matches from the start, not overlapping; at most `limit`.
    std::vector<qint64> matches(const plumacode::hextools::BytePattern& pattern, qint64 limit) const;
    bool ignoreCase() const;
    void listBookmarks();
    void colourStructure();
    QTreeWidgetItem* structureItem(const plumacode::templates::Field& field) const;
    // The selection, else the whole file (up to 512 MB), once it is all here.
    std::optional<std::pair<qint64, qint64>> selectionOrAll();
    bool writeFile(const QString& path, const QByteArray& bytes);
    // The selection, or a message saying to select bytes first.
    std::optional<std::pair<qint64, qint64>> selectedRange();

    HexView* view_ = nullptr;
    QWidget* findBar_ = nullptr;
    QWidget* goToBar_ = nullptr;
    QLineEdit* findField_ = nullptr;
    QLineEdit* goToField_ = nullptr;
    QLabel* goToLabel_ = nullptr;
    bool settingBase_ = false;
    QComboBox* mode_ = nullptr;
    QCheckBox* bigEndian_ = nullptr;
    QCheckBox* matchCase_ = nullptr;
    QWidget* replaceRow_ = nullptr;
    QLineEdit* replaceField_ = nullptr;
    QTreeWidget* results_ = nullptr;
    QLabel* message_ = nullptr;
    HexInspector* inspector_ = nullptr;
    QWidget* bytesBar_ = nullptr;
    QComboBox* bytesTool_ = nullptr;
    QLabel* bytesCountLabel_ = nullptr;
    QLineEdit* bytesCount_ = nullptr;
    QLineEdit* bytesPattern_ = nullptr;
    QPointer<QDialog> checksumsDialog_;
    QTabWidget* side_ = nullptr;
    QTreeWidget* bookmarkList_ = nullptr;
    QWidget* bookmarkBar_ = nullptr;
    QLineEdit* bookmarkNote_ = nullptr;
    QComboBox* bookmarkColour_ = nullptr;
    bool listingBookmarks_ = false;
    HexMinimap* minimap_ = nullptr;
    HexPicture* picture_ = nullptr;
    HexDisassembly* disassembly_ = nullptr;
    QPointer<QDialog> statisticsDialog_;
    QPointer<QDialog> xorDialog_;
    QPointer<QDialog> relativeDialog_;
    QPointer<QDialog> yaraDialog_;
    static constexpr int kUserTemplate = 1000;  // Format's data for the templates of one's own
    QStringList extraTemplates_;
    QStringList templatePaths_;
    QString recordsPath_;
    plumacode::records::Format recordsFormat_ = plumacode::records::Format::IntelHex;
    std::optional<quint64> recordsStart_;
    QWidget* stringsTab_ = nullptr;
    QTreeWidget* stringList_ = nullptr;
    QSpinBox* stringMinimum_ = nullptr;
    QCheckBox* stringUtf16_ = nullptr;
    QLabel* stringMessage_ = nullptr;
    QWidget* serverNotice_ = nullptr;
    QLabel* serverNoticeText_ = nullptr;
    QWidget* structureTab_ = nullptr;
    QTreeWidget* structureTree_ = nullptr;
    QComboBox* structureFormat_ = nullptr;
    QCheckBox* structureColours_ = nullptr;
    QLabel* structureMessage_ = nullptr;
    QTimer* structureTimer_ = nullptr;
    std::vector<plumacode::templates::Field> structure_;
    bool structureRead_ = false;
};
