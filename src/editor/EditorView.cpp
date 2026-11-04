// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "editor/EditorView.h"

#include <ILexer.h>
#include <Lexilla.h>
#include <SciLexer.h>
#include <Scintilla.h>

#include <QFontDatabase>
#include <QPalette>

namespace {

// Minimal phase-0 palette. Themes will move to resources/themes/*.jsonc.
struct Palette {
    int background, foreground, comment, keyword, string, number, op, lineNumberBg, lineNumberFg;
};

constexpr Palette kLight{0xFFFFFF, 0x24292F, 0x6E7781, 0xCF222E, 0x0A3069, 0x0550AE,
                         0x24292F, 0xF6F8FA, 0x8C959F};
constexpr Palette kDark{0x1E1E1E, 0xD4D4D4, 0x6A9955, 0x569CD6, 0xCE9178, 0xB5CEA8,
                        0xD4D4D4, 0x1E1E1E, 0x858585};

// Scintilla colours are 0xBBGGRR.
constexpr sptr_t bgr(int rgb) {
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
    const Palette& pal = systemIsDark(this) ? kDark : kLight;
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const QByteArray family = mono.family().toUtf8();

    send(SCI_STYLESETFONT, STYLE_DEFAULT, reinterpret_cast<sptr_t>(family.constData()));
    send(SCI_STYLESETSIZE, STYLE_DEFAULT, 13);
    send(SCI_STYLESETFORE, STYLE_DEFAULT, bgr(pal.foreground));
    send(SCI_STYLESETBACK, STYLE_DEFAULT, bgr(pal.background));
    send(SCI_STYLECLEARALL);

    send(SCI_STYLESETFORE, STYLE_LINENUMBER, bgr(pal.lineNumberFg));
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, bgr(pal.lineNumberBg));
    send(SCI_SETCARETFORE, bgr(pal.foreground));
    send(SCI_SETCARETLINEBACK, bgr(systemIsDark(this) ? 0x2A2A2A : 0xF5F5F5));
    send(SCI_SETSELBACK, 1, bgr(systemIsDark(this) ? 0x264F78 : 0xADD6FF));

    if (language_.lexer == nullptr) {
        updateLineNumberMargin();
        return;
    }

    const std::string lexer = language_.lexer;
    auto style = [this](int id, int rgb, bool bold = false, bool italic = false) {
        send(SCI_STYLESETFORE, id, bgr(rgb));
        if (bold) send(SCI_STYLESETBOLD, id, 1);
        if (italic) send(SCI_STYLESETITALIC, id, 1);
    };

    if (lexer == "cpp") {
        for (int id : {SCE_C_COMMENT, SCE_C_COMMENTLINE, SCE_C_COMMENTDOC, SCE_C_COMMENTLINEDOC})
            style(id, pal.comment, false, true);
        style(SCE_C_WORD, pal.keyword, true);
        for (int id : {SCE_C_STRING, SCE_C_CHARACTER, SCE_C_STRINGRAW, SCE_C_VERBATIM,
                       SCE_C_TRIPLEVERBATIM})
            style(id, pal.string);
        style(SCE_C_NUMBER, pal.number);
        style(SCE_C_PREPROCESSOR, pal.keyword);
        style(SCE_C_OPERATOR, pal.op);
    } else if (lexer == "python") {
        for (int id : {SCE_P_COMMENTLINE, SCE_P_COMMENTBLOCK}) style(id, pal.comment, false, true);
        style(SCE_P_WORD, pal.keyword, true);
        for (int id : {SCE_P_STRING, SCE_P_CHARACTER, SCE_P_TRIPLE, SCE_P_TRIPLEDOUBLE,
                       SCE_P_FSTRING, SCE_P_FCHARACTER, SCE_P_FTRIPLE, SCE_P_FTRIPLEDOUBLE})
            style(id, pal.string);
        style(SCE_P_NUMBER, pal.number);
        style(SCE_P_DECORATOR, pal.keyword);
    } else if (lexer == "rust") {
        for (int id : {SCE_RUST_COMMENTBLOCK, SCE_RUST_COMMENTLINE, SCE_RUST_COMMENTBLOCKDOC,
                       SCE_RUST_COMMENTLINEDOC})
            style(id, pal.comment, false, true);
        style(SCE_RUST_WORD, pal.keyword, true);
        for (int id : {SCE_RUST_STRING, SCE_RUST_STRINGR, SCE_RUST_CHARACTER})
            style(id, pal.string);
        style(SCE_RUST_NUMBER, pal.number);
    } else if (lexer == "markdown") {
        for (int id : {SCE_MARKDOWN_HEADER1, SCE_MARKDOWN_HEADER2, SCE_MARKDOWN_HEADER3,
                       SCE_MARKDOWN_HEADER4, SCE_MARKDOWN_HEADER5, SCE_MARKDOWN_HEADER6})
            style(id, pal.keyword, true);
        style(SCE_MARKDOWN_STRONG1, pal.foreground, true);
        style(SCE_MARKDOWN_STRONG2, pal.foreground, true);
        style(SCE_MARKDOWN_EM1, pal.foreground, false, true);
        style(SCE_MARKDOWN_EM2, pal.foreground, false, true);
        for (int id : {SCE_MARKDOWN_CODE, SCE_MARKDOWN_CODE2, SCE_MARKDOWN_CODEBK})
            style(id, pal.string);
        style(SCE_MARKDOWN_LINK, pal.number);
    } else if (lexer == "json") {
        style(SCE_JSON_PROPERTYNAME, pal.keyword);
        style(SCE_JSON_STRING, pal.string);
        style(SCE_JSON_NUMBER, pal.number);
        style(SCE_JSON_KEYWORD, pal.keyword, true);
        for (int id : {SCE_JSON_LINECOMMENT, SCE_JSON_BLOCKCOMMENT})
            style(id, pal.comment, false, true);
    } else if (lexer == "bash") {
        style(SCE_SH_COMMENTLINE, pal.comment, false, true);
        style(SCE_SH_WORD, pal.keyword, true);
        for (int id : {SCE_SH_STRING, SCE_SH_CHARACTER}) style(id, pal.string);
        style(SCE_SH_NUMBER, pal.number);
    }
    // Remaining lexers use the default style until themes land in phase 2.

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

void EditorView::updateLineNumberMargin() {
    const auto lines = static_cast<long long>(send(SCI_GETLINECOUNT));
    QByteArray sample = "_" + QByteArray::number(qMax(lines, 99LL));
    const auto width = send(SCI_TEXTWIDTH, STYLE_LINENUMBER,
                            reinterpret_cast<sptr_t>(sample.constData()));
    send(SCI_SETMARGINWIDTHN, 0, width + 8);
}
