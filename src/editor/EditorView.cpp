// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "editor/EditorView.h"

#include <ILexer.h>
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

void EditorView::applyDefaults() {
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    // The buffer always uses '\n'; the file's own line endings are applied when saving (F-03).
    send(SCI_SETEOLMODE, SC_EOL_LF);
    send(SCI_SETTECHNOLOGY, SC_TECHNOLOGY_DEFAULT);
    send(SCI_SETBUFFEREDDRAW, 0);  // Qt already double-buffers.

    // Multi-cursor, Sublime style (E-02).
    send(SCI_SETMULTIPLESELECTION, 1);
    send(SCI_SETADDITIONALSELECTIONTYPING, 1);
    send(SCI_SETMULTIPASTE, SC_MULTIPASTE_EACH);
    send(SCI_SETMOUSESELECTIONRECTANGULARSWITCH, 1);
    send(SCI_SETRECTANGULARSELECTIONMODIFIER, SCMOD_ALT);
    send(SCI_SETVIRTUALSPACEOPTIONS, SCVS_RECTANGULARSELECTION);

    send(SCI_SETTABWIDTH, 4);
    send(SCI_SETUSETABS, 0);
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
    send(SCI_COLOURISE, 0, -1);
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
