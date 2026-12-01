// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "editor/IndentFolder.h"

#include <ILexer.h>
#include <Scintilla.h>

#include <algorithm>

namespace {

// A blank line's level comes from the next line with text; this many blank lines at most are
// looked through.
constexpr Sci_Position kMaxBlankLookahead = 1000;

class IndentFolder final : public Scintilla::ILexer5 {
public:
    int SCI_METHOD Version() const override { return Scintilla::lvRelease5; }
    void SCI_METHOD Release() override { delete this; }
    const char* SCI_METHOD PropertyNames() override { return ""; }
    int SCI_METHOD PropertyType(const char*) override { return 0; }
    const char* SCI_METHOD DescribeProperty(const char*) override { return ""; }
    Sci_Position SCI_METHOD PropertySet(const char*, const char*) override { return -1; }
    const char* SCI_METHOD DescribeWordListSets() override { return ""; }
    Sci_Position SCI_METHOD WordListSet(int, const char*) override { return -1; }

    // Nothing to colour: every character keeps the default style.
    void SCI_METHOD Lex(Sci_PositionU startPos, Sci_Position length, int, Scintilla::IDocument* doc) override {
        if (length <= 0) return;
        doc->StartStyling(Sci_Position(startPos));
        doc->SetStyleFor(length, 0);
    }

    void SCI_METHOD Fold(Sci_PositionU startPos, Sci_Position length, int, Scintilla::IDocument* doc) override {
        const Sci_Position lines = doc->LineFromPosition(doc->Length()) + 1;
        // From the line above (its header flag depends on this one), and from a line with text.
        Sci_Position line = std::max<Sci_Position>(0, doc->LineFromPosition(Sci_Position(startPos)) - 1);
        while (line > 0 && blank(doc, line)) --line;
        const Sci_Position last = doc->LineFromPosition(Sci_Position(startPos) + length);
        Sci_Position nextText = -1;  // the next line with text after `line`, once found
        for (; line <= last && line < lines; ++line) {
            if (nextText <= line) nextText = nextLineWithText(doc, line + 1, lines);
            int level = SC_FOLDLEVELBASE;
            if (blank(doc, line)) {
                const int below = nextText < lines ? indentation(doc, nextText) : 0;
                level += below;
                level |= SC_FOLDLEVELWHITEFLAG;
            } else {
                const int own = indentation(doc, line);
                level += own;
                if (nextText < lines && indentation(doc, nextText) > own) level |= SC_FOLDLEVELHEADERFLAG;
            }
            if (doc->GetLevel(line) != level) doc->SetLevel(line, level);
        }
    }

    void* SCI_METHOD PrivateCall(int, void*) override { return nullptr; }
    int SCI_METHOD LineEndTypesSupported() override { return SC_LINE_END_TYPE_DEFAULT; }
    int SCI_METHOD AllocateSubStyles(int, int) override { return -1; }
    int SCI_METHOD SubStylesStart(int) override { return -1; }
    int SCI_METHOD SubStylesLength(int) override { return 0; }
    int SCI_METHOD StyleFromSubStyle(int subStyle) override { return subStyle; }
    int SCI_METHOD PrimaryStyleFromStyle(int style) override { return style; }
    void SCI_METHOD FreeSubStyles() override {}
    void SCI_METHOD SetIdentifiers(int, const char*) override {}
    int SCI_METHOD DistanceToSecondaryStyles() override { return 0; }
    const char* SCI_METHOD GetSubStyleBases() override { return ""; }
    int SCI_METHOD NamedStyles() override { return 1; }
    const char* SCI_METHOD NameOfStyle(int) override { return "default"; }
    const char* SCI_METHOD TagsOfStyle(int) override { return ""; }
    const char* SCI_METHOD DescriptionOfStyle(int) override { return ""; }
    const char* SCI_METHOD GetName() override { return "plumacode-indent"; }
    int SCI_METHOD GetIdentifier() override { return 0; }
    const char* SCI_METHOD PropertyGet(const char*) override { return ""; }

private:
    static bool blank(Scintilla::IDocument* doc, Sci_Position line) {
        const Sci_Position start = doc->LineStart(line);
        const Sci_Position end = doc->LineEnd(line);
        char c = 0;
        for (Sci_Position p = start; p < end; ++p) {
            doc->GetCharRange(&c, p, 1);
            if (c != ' ' && c != '\t') return false;
        }
        return true;
    }
    // In columns (a tab to the document's tab width), within the fold level's range.
    static int indentation(Scintilla::IDocument* doc, Sci_Position line) {
        return std::min(doc->GetLineIndentation(line), SC_FOLDLEVELNUMBERMASK - SC_FOLDLEVELBASE);
    }
    static Sci_Position nextLineWithText(Scintilla::IDocument* doc, Sci_Position from, Sci_Position lines) {
        const Sci_Position stop = std::min(lines, from + kMaxBlankLookahead);
        for (Sci_Position line = from; line < stop; ++line)
            if (!blank(doc, line)) return line;
        return stop;  // all blank: the end of the document, or a line taken as if it had text
    }
};

}  // namespace

Scintilla::ILexer5* createIndentFolder() { return new IndentFolder; }
