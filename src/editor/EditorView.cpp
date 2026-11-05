// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "editor/EditorView.h"

#include <ILexer.h>
#include <Lexilla.h>
#include <SciLexer.h>
#include <Scintilla.h>

#include <QFontDatabase>

#include "core/SyntaxHighlighter.h"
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

    auto style = [this](int id, int rgb, bool bold = false, bool italic = false) {
        send(SCI_STYLESETFORE, id, bgr(rgb));
        if (bold) send(SCI_STYLESETBOLD, id, 1);
        if (italic) send(SCI_STYLESETITALIC, id, 1);
    };
    // Lexilla styles 0-31 and 40-127 (32-39 are Scintilla's predefined styles), classified by
    // the shared token mapping (also used by the Markdown code blocks).
    for (int id = 0; id < 128; ++id) {
        if (id >= STYLE_DEFAULT && id <= STYLE_LASTPREDEFINED) continue;
        switch (plumacode::tokenForStyle(language_.lexer, id)) {
        case plumacode::Token::Comment: style(id, pal.comment, false, true); break;
        case plumacode::Token::Keyword:
        case plumacode::Token::Heading: style(id, pal.keyword, true); break;
        case plumacode::Token::Preprocessor: style(id, pal.keyword); break;
        case plumacode::Token::String: style(id, pal.string); break;
        case plumacode::Token::Number:
        case plumacode::Token::Link: style(id, pal.number); break;
        case plumacode::Token::Operator: style(id, pal.op); break;
        case plumacode::Token::Emphasis: style(id, pal.foreground, false, true); break;
        case plumacode::Token::Default: break;
        }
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

void EditorView::updateLineNumberMargin() {
    const auto lines = static_cast<long long>(send(SCI_GETLINECOUNT));
    QByteArray sample = "_" + QByteArray::number(qMax(lines, 99LL));
    const auto width = send(SCI_TEXTWIDTH, STYLE_LINENUMBER,
                            reinterpret_cast<sptr_t>(sample.constData()));
    send(SCI_SETMARGINWIDTHN, 0, width + 8);
}
