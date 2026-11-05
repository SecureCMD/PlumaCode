// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "editor/EditorView.h"

#include <ILexer.h>
#include <ILoader.h>
#include <Lexilla.h>
#include <SciLexer.h>
#include <Scintilla.h>

#include <QFontDatabase>

#include "core/SyntaxHighlighter.h"
#include "core/Theme.h"
#include <QPalette>

namespace {

// Scintilla colours are 0xBBGGRR.
constexpr sptr_t bgr(plumacode::Rgb rgb) {
    return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

bool systemIsDark(const QWidget* w) {
    const QPalette p = w->palette();
    return p.color(QPalette::Window).lightness() < p.color(QPalette::WindowText).lightness();
}

}  // namespace

EditorView::EditorView(QWidget* parent) : ScintillaEditBase(parent) {
    applyDefaults();
    applyStyles();
    connect(this, &ScintillaEditBase::linesAdded, this, [this](Scintilla::Position) {
        updateLineNumberMargin();
    });
}

// Settings that Scintilla stores in the document, not in the view: they are applied again
// when the view gets a new document (adoptDocument).
void EditorView::applyDocumentSettings() {
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    // The buffer always uses '\n'; the file's own line endings are applied when saving (F-03).
    send(SCI_SETEOLMODE, SC_EOL_LF);
}

void EditorView::applyDefaults() {
    applyDocumentSettings();
    send(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DEFAULT);
    send(SCI_SETBUFFEREDDRAW, 0);  // Qt already double-buffers.

    // Multi-cursor, Sublime style (E-02).
    send(SCI_SETMULTIPLESELECTION, 1);
    send(SCI_SETADDITIONALSELECTIONTYPING, 1);
    send(SCI_SETMULTIPASTE, SC_MULTIPASTE_EACH);
    send(SCI_SETMOUSESELECTIONRECTANGULARSWITCH, 1);
    send(SCI_SETRECTANGULARSELECTIONMODIFIER, SCMOD_ALT);
    send(SCI_SETVIRTUALSPACEOPTIONS, SCVS_RECTANGULARSELECTION);

    setIndentation(false, 4);
    send(SCI_SETINDENTATIONGUIDES, SC_IV_LOOKBOTH);
    send(SCI_SETSCROLLWIDTHTRACKING, 1);
    send(SCI_SETSCROLLWIDTH, 1);
    send(SCI_SETENDATLASTLINE, 0);
    send(SCI_SETCARETLINEVISIBLEALWAYS, 1);

    // Margins: 0 = line numbers, 1 = unused (symbols), 2 = folding (later).
    send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    send(SCI_SETMARGINWIDTHN, 1, 0);
    send(SCI_SETMARGINLEFT, 0, 4);
}

void EditorView::applyStyles() {
    // Colours from the built-in theme of the system's light/dark setting (U-03).
    const plumacode::Theme& theme = plumacode::Theme::builtin(systemIsDark(this));
    const plumacode::Theme::Editor& e = theme.editor;
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const QByteArray family = mono.family().toUtf8();

    send(SCI_STYLESETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(family.constData()));
    send(SCI_STYLESETSIZE, STYLE_DEFAULT, 13);
    send(SCI_STYLESETFORE, STYLE_DEFAULT, bgr(e.foreground));
    send(SCI_STYLESETBACK, STYLE_DEFAULT, bgr(e.background));
    // With a monospaced font, ASCII text is measured by arithmetic instead of shaping it with
    // the platform (Qt shapes each run with HarfBuzz): long lines lay out ~10x faster.
    send(SCI_STYLESETCHECKMONOSPACED, STYLE_DEFAULT, 1);
    send(SCI_STYLECLEARALL);

    send(SCI_STYLESETFORE, STYLE_LINENUMBER, bgr(e.lineNumber));
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, bgr(e.lineNumberBackground));
    send(SCI_SETCARETFORE, bgr(e.caret));
    send(SCI_SETCARETLINEBACK, bgr(e.currentLine));
    send(SCI_SETSELBACK, 1, bgr(e.selection));

    if (language_.lexer == nullptr) {
        updateLineNumberMargin();
        return;
    }

    // Lexilla styles 0-31 and 40-127 (32-39 are Scintilla's predefined styles), classified by
    // the shared token mapping (also used by the Markdown code blocks).
    for (int id = 0; id < 128; ++id) {
        if (id >= STYLE_DEFAULT && id <= STYLE_LASTPREDEFINED) continue;
        const plumacode::Token token = plumacode::tokenForStyle(language_.lexer, id);
        if (token == plumacode::Token::Default) continue;
        const plumacode::TextStyle& style = theme.style(token);
        if (style.hasColor) send(SCI_STYLESETFORE, id, bgr(style.color));
        if (style.bold) send(SCI_STYLESETBOLD, id, 1);
        if (style.italic) send(SCI_STYLESETITALIC, id, 1);
    }

    updateLineNumberMargin();
}

void EditorView::setLanguage(const Language& language) {
    language_ = language;
    if (language_.lexer != nullptr) {
        Scintilla::ILexer5* lexer = CreateLexer(language_.lexer);
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lexer));
        send(SCI_SETKEYWORDS, 0, reinterpret_cast<sptr_t>(language_.keywords));
    } else {
        send(SCI_SETILEXER, 0, 0);
    }
    applyStyles();
    // Restyle lazily, only what is shown: SCI_COLOURISE(0, -1) would lex the whole document
    // on the GUI thread (~300 ms for 20 MB of C++).
    send(SCI_STARTSTYLING, 0);
}

void EditorView::setContent(const QByteArray& utf8) {
    send(SCI_CLEARALL);
    send(SCI_APPENDTEXT, static_cast<uptr_t>(utf8.size()),
         reinterpret_cast<sptr_t>(utf8.constData()));
    send(SCI_EMPTYUNDOBUFFER);
    send(SCI_SETSAVEPOINT);
    send(SCI_GOTOPOS, 0);
    updateLineNumberMargin();
}

Scintilla::ILoader* EditorView::createLoader(qsizetype expectedBytes) {
    const auto lines = send(SCI_GETLINECOUNT);
    auto* loader = reinterpret_cast<Scintilla::ILoader*>(send(SCI_CREATELOADER, uptr_t(expectedBytes), SC_DOCUMENTOPTION_DEFAULT));
    if (lines > 1) {
        // SCI_CREATELOADER also resets this view's line visibility (Scintilla 5.6.9: Editor.cxx,
        // Message::CreateLoader), after which only the first line is displayed. Giving the view
        // its own document again rebuilds it; the caret and scroll position are restored.
        const auto caret = send(SCI_GETCURRENTPOS);
        const auto anchor = send(SCI_GETANCHOR);
        const auto firstLine = send(SCI_GETFIRSTVISIBLELINE);
        const auto xOffset = send(SCI_GETXOFFSET);
        const sptr_t document = send(SCI_GETDOCPOINTER);
        send(SCI_ADDREFDOCUMENT, 0, document);
        send(SCI_SETDOCPOINTER, 0, document);
        send(SCI_RELEASEDOCUMENT, 0, document);
        send(SCI_SETSEL, anchor, caret);
        send(SCI_SETFIRSTVISIBLELINE, firstLine);
        send(SCI_SETXOFFSET, xOffset);
    }
    return loader;
}

void EditorView::adoptDocument(void* document) {
    const bool tabs = usesTabs();
    const int width = indentWidth();
    send(SCI_SETDOCPOINTER, 0, reinterpret_cast<sptr_t>(document));
    send(SCI_RELEASEDOCUMENT, 0, reinterpret_cast<sptr_t>(document));  // the view holds it now
    applyDocumentSettings();
    setIndentation(tabs, width);
    setLanguage(language_);  // the lexer belongs to the document
    send(SCI_SETUNDOCOLLECTION, 1);  // loaders turn it off
    send(SCI_EMPTYUNDOBUFFER);
    send(SCI_SETSAVEPOINT);
    send(SCI_GOTOPOS, 0);
    updateLineNumberMargin();
}

QByteArray EditorView::content() const {
    const auto length = static_cast<qsizetype>(send(SCI_GETLENGTH));
    // SCI_GETCHARACTERPOINTER returns a pointer into Scintilla's buffer (made contiguous).
    const auto* data = reinterpret_cast<const char*>(send(SCI_GETCHARACTERPOINTER));
    return QByteArray(data, length);
}

bool EditorView::isModified() const {
    return send(SCI_GETMODIFY) != 0;
}

void EditorView::markSaved() {
    send(SCI_SETSAVEPOINT);
}

bool EditorView::usesTabs() const {
    return send(SCI_GETUSETABS) != 0;
}

int EditorView::indentWidth() const {
    const auto indent = static_cast<int>(send(SCI_GETINDENT));
    return indent > 0 ? indent : static_cast<int>(send(SCI_GETTABWIDTH));
}

void EditorView::setIndentation(bool tabs, int width) {
    send(SCI_SETUSETABS, tabs ? 1 : 0);
    send(SCI_SETTABWIDTH, width);
    send(SCI_SETINDENT, width);
}

int EditorView::caretLine() const {
    return static_cast<int>(send(SCI_LINEFROMPOSITION, send(SCI_GETCURRENTPOS))) + 1;
}

int EditorView::caretColumn() const {
    return static_cast<int>(send(SCI_GETCOLUMN, send(SCI_GETCURRENTPOS))) + 1;
}

qsizetype EditorView::selectedCharacters() const {
    qsizetype count = 0;
    const auto selections = send(SCI_GETSELECTIONS);
    for (sptr_t i = 0; i < selections; ++i)
        count += send(SCI_COUNTCHARACTERS, send(SCI_GETSELECTIONNSTART, i), send(SCI_GETSELECTIONNEND, i));
    return count;
}

void EditorView::updateLineNumberMargin() {
    const auto lines = static_cast<long long>(send(SCI_GETLINECOUNT));
    QByteArray sample = "_" + QByteArray::number(qMax(lines, 99LL));
    const auto width = send(SCI_TEXTWIDTH, STYLE_LINENUMBER,
                            reinterpret_cast<sptr_t>(sample.constData()));
    send(SCI_SETMARGINWIDTHN, 0, width + 8);
}
