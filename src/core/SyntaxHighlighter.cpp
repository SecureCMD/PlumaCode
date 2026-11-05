// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/SyntaxHighlighter.h"

#include <ILexer.h>
#include <Lexilla.h>
#include <SciLexer.h>

#include <algorithm>
#include <cstring>
#include <string_view>

namespace plumacode {

namespace {

// In-memory document for running a Lexilla lexer without Scintilla. UTF-8, '\n' or "\r\n"
// line endings. Folding and decorations are accepted and ignored.
class TextDocument final : public Scintilla::IDocument {
public:
    explicit TextDocument(QByteArrayView text) : text_(text.data(), size_t(text.size())), styles_(text_.size(), 0) {
        lineStarts_.push_back(0);
        for (size_t i = 0; i < text_.size(); ++i)
            if (text_[i] == '\n') lineStarts_.push_back(Sci_Position(i + 1));
        levels_.assign(lineStarts_.size() + 1, 0x400);  // SC_FOLDLEVELBASE
        states_.assign(lineStarts_.size() + 1, 0);
    }

    const std::vector<char>& styles() const { return styles_; }

    int SCI_METHOD Version() const override { return Scintilla::dvRelease4; }
    void SCI_METHOD SetErrorStatus(int) override {}
    Sci_Position SCI_METHOD Length() const override { return Sci_Position(text_.size()); }
    void SCI_METHOD GetCharRange(char* buffer, Sci_Position position, Sci_Position length) const override {
        const Sci_Position size = Length();
        const Sci_Position from = std::clamp<Sci_Position>(position, 0, size);
        const Sci_Position to = std::clamp<Sci_Position>(position + length, from, size);
        std::memcpy(buffer, text_.data() + from, size_t(to - from));
        if (to - from < length) std::memset(buffer + (to - from), 0, size_t(length - (to - from)));
    }
    char SCI_METHOD StyleAt(Sci_Position position) const override {
        return position >= 0 && position < Length() ? styles_[size_t(position)] : 0;
    }
    Sci_Position SCI_METHOD LineFromPosition(Sci_Position position) const override {
        const auto it = std::upper_bound(lineStarts_.begin(), lineStarts_.end(), position);
        return Sci_Position(it - lineStarts_.begin()) - 1;
    }
    Sci_Position SCI_METHOD LineStart(Sci_Position line) const override {
        if (line <= 0) return 0;
        if (line >= Sci_Position(lineStarts_.size())) return Length();
        return lineStarts_[size_t(line)];
    }
    Sci_Position SCI_METHOD LineEnd(Sci_Position line) const override {
        Sci_Position end = LineStart(line + 1);
        if (line + 1 < Sci_Position(lineStarts_.size())) {
            --end;  // the '\n'
            if (end > LineStart(line) && text_[size_t(end - 1)] == '\r') --end;
        }
        return end;
    }
    int SCI_METHOD GetLevel(Sci_Position line) const override { return at(levels_, line); }
    int SCI_METHOD SetLevel(Sci_Position line, int level) override { return set(levels_, line, level); }
    int SCI_METHOD GetLineState(Sci_Position line) const override { return at(states_, line); }
    int SCI_METHOD SetLineState(Sci_Position line, int state) override { return set(states_, line, state); }
    void SCI_METHOD StartStyling(Sci_Position position) override { styling_ = position; }
    bool SCI_METHOD SetStyleFor(Sci_Position length, char style) override {
        for (Sci_Position i = 0; i < length && styling_ < Length(); ++i) styles_[size_t(styling_++)] = style;
        return true;
    }
    bool SCI_METHOD SetStyles(Sci_Position length, const char* styles) override {
        for (Sci_Position i = 0; i < length && styling_ < Length(); ++i) styles_[size_t(styling_++)] = styles[i];
        return true;
    }
    void SCI_METHOD DecorationSetCurrentIndicator(int) override {}
    void SCI_METHOD DecorationFillRange(Sci_Position, int, Sci_Position) override {}
    void SCI_METHOD ChangeLexerState(Sci_Position, Sci_Position) override {}
    int SCI_METHOD CodePage() const override { return 65001; }  // SC_CP_UTF8
    bool SCI_METHOD IsDBCSLeadByte(char) const override { return false; }
    const char* SCI_METHOD BufferPointer() override { return text_.c_str(); }
    int SCI_METHOD GetLineIndentation(Sci_Position line) override {
        int indent = 0;
        for (Sci_Position i = LineStart(line); i < LineEnd(line); ++i) {
            if (text_[size_t(i)] == ' ')
                ++indent;
            else if (text_[size_t(i)] == '\t')
                indent = (indent / 8 + 1) * 8;
            else
                break;
        }
        return indent;
    }
    Sci_Position SCI_METHOD GetRelativePosition(Sci_Position start, Sci_Position characterOffset) const override {
        Sci_Position pos = start;
        while (characterOffset > 0 && pos < Length()) {
            ++pos;
            while (pos < Length() && (uchar(text_[size_t(pos)]) & 0xC0) == 0x80) ++pos;
            --characterOffset;
        }
        while (characterOffset < 0 && pos > 0) {
            --pos;
            while (pos > 0 && (uchar(text_[size_t(pos)]) & 0xC0) == 0x80) --pos;
            ++characterOffset;
        }
        return characterOffset == 0 ? pos : -1;
    }
    int SCI_METHOD GetCharacterAndWidth(Sci_Position position, Sci_Position* width) const override {
        // Like Scintilla's Document: outside the text the character is 0 and its width is 1
        // (a width of 0 would stop lexers from advancing at the end of the text).
        if (position < 0 || position >= Length()) {
            if (width) *width = 1;
            return 0;
        }
        const uchar lead = uchar(text_[size_t(position)]);
        int length = lead < 0x80 ? 1 : lead < 0xC0 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF8 ? 4 : 1;
        for (int i = 1; i < length; ++i) {
            if (position + i >= Length() || (uchar(text_[size_t(position + i)]) & 0xC0) != 0x80) {
                length = 1;  // invalid sequence: one byte at a time
                break;
            }
        }
        if (width) *width = std::min<Sci_Position>(length, Length() - position);
        if (length == 1) return lead;
        int cp = lead & (0x7F >> length);
        for (int i = 1; i < length && position + i < Length(); ++i) cp = (cp << 6) | (uchar(text_[size_t(position + i)]) & 0x3F);
        return cp;
    }

private:
    static int at(const std::vector<int>& v, Sci_Position line) {
        return line >= 0 && line < Sci_Position(v.size()) ? v[size_t(line)] : 0;
    }
    static int set(std::vector<int>& v, Sci_Position line, int value) {
        if (line < 0 || line >= Sci_Position(v.size())) return 0;
        const int old = v[size_t(line)];
        v[size_t(line)] = value;
        return old;
    }

    std::string text_;
    std::vector<char> styles_;
    std::vector<Sci_Position> lineStarts_;
    std::vector<int> levels_;
    std::vector<int> states_;
    Sci_Position styling_ = 0;
};

bool in(int style, std::initializer_list<int> styles) {
    return std::find(styles.begin(), styles.end(), style) != styles.end();
}

}  // namespace

Token tokenForStyle(const char* lexerName, int s) {
    if (!lexerName) return Token::Default;
    const std::string_view lexer(lexerName);
    if (lexer == "cpp") {
        if (in(s, {SCE_C_COMMENT, SCE_C_COMMENTLINE, SCE_C_COMMENTDOC, SCE_C_COMMENTLINEDOC})) return Token::Comment;
        if (s == SCE_C_WORD) return Token::Keyword;
        if (in(s, {SCE_C_STRING, SCE_C_CHARACTER, SCE_C_STRINGRAW, SCE_C_VERBATIM, SCE_C_TRIPLEVERBATIM}))
            return Token::String;
        if (s == SCE_C_NUMBER) return Token::Number;
        if (s == SCE_C_PREPROCESSOR) return Token::Preprocessor;
        if (s == SCE_C_OPERATOR) return Token::Operator;
    } else if (lexer == "python") {
        if (in(s, {SCE_P_COMMENTLINE, SCE_P_COMMENTBLOCK})) return Token::Comment;
        if (s == SCE_P_WORD) return Token::Keyword;
        if (in(s, {SCE_P_STRING, SCE_P_CHARACTER, SCE_P_TRIPLE, SCE_P_TRIPLEDOUBLE, SCE_P_FSTRING, SCE_P_FCHARACTER,
                   SCE_P_FTRIPLE, SCE_P_FTRIPLEDOUBLE}))
            return Token::String;
        if (s == SCE_P_NUMBER) return Token::Number;
        if (s == SCE_P_DECORATOR) return Token::Preprocessor;
        if (s == SCE_P_OPERATOR) return Token::Operator;
    } else if (lexer == "rust") {
        if (in(s, {SCE_RUST_COMMENTBLOCK, SCE_RUST_COMMENTLINE, SCE_RUST_COMMENTBLOCKDOC, SCE_RUST_COMMENTLINEDOC}))
            return Token::Comment;
        if (s == SCE_RUST_WORD) return Token::Keyword;
        if (in(s, {SCE_RUST_STRING, SCE_RUST_STRINGR, SCE_RUST_CHARACTER})) return Token::String;
        if (s == SCE_RUST_NUMBER) return Token::Number;
        if (s == SCE_RUST_OPERATOR) return Token::Operator;
    } else if (lexer == "markdown") {
        if (in(s, {SCE_MARKDOWN_HEADER1, SCE_MARKDOWN_HEADER2, SCE_MARKDOWN_HEADER3, SCE_MARKDOWN_HEADER4,
                   SCE_MARKDOWN_HEADER5, SCE_MARKDOWN_HEADER6}))
            return Token::Heading;
        if (in(s, {SCE_MARKDOWN_STRONG1, SCE_MARKDOWN_STRONG2, SCE_MARKDOWN_EM1, SCE_MARKDOWN_EM2}))
            return Token::Emphasis;
        if (in(s, {SCE_MARKDOWN_CODE, SCE_MARKDOWN_CODE2, SCE_MARKDOWN_CODEBK})) return Token::String;
        if (s == SCE_MARKDOWN_LINK) return Token::Link;
    } else if (lexer == "json") {
        if (s == SCE_JSON_PROPERTYNAME) return Token::Keyword;
        if (s == SCE_JSON_STRING) return Token::String;
        if (s == SCE_JSON_NUMBER) return Token::Number;
        if (s == SCE_JSON_KEYWORD) return Token::Keyword;
        if (in(s, {SCE_JSON_LINECOMMENT, SCE_JSON_BLOCKCOMMENT})) return Token::Comment;
        if (s == SCE_JSON_OPERATOR) return Token::Operator;
    } else if (lexer == "bash") {
        if (s == SCE_SH_COMMENTLINE) return Token::Comment;
        if (s == SCE_SH_WORD) return Token::Keyword;
        if (in(s, {SCE_SH_STRING, SCE_SH_CHARACTER})) return Token::String;
        if (s == SCE_SH_NUMBER) return Token::Number;
        if (s == SCE_SH_OPERATOR) return Token::Operator;
    } else if (lexer == "yaml") {
        if (s == SCE_YAML_COMMENT) return Token::Comment;
        if (s == SCE_YAML_IDENTIFIER) return Token::Keyword;  // keys
        if (s == SCE_YAML_KEYWORD) return Token::Preprocessor;
        if (s == SCE_YAML_NUMBER) return Token::Number;
        if (in(s, {SCE_YAML_REFERENCE, SCE_YAML_DOCUMENT})) return Token::Preprocessor;
        if (s == SCE_YAML_OPERATOR) return Token::Operator;
    } else if (lexer == "toml") {
        if (s == SCE_TOML_COMMENT) return Token::Comment;
        if (in(s, {SCE_TOML_KEY, SCE_TOML_TABLE})) return Token::Keyword;
        if (in(s, {SCE_TOML_STRING_SQ, SCE_TOML_STRING_DQ, SCE_TOML_TRIPLE_STRING_SQ, SCE_TOML_TRIPLE_STRING_DQ}))
            return Token::String;
        if (in(s, {SCE_TOML_NUMBER, SCE_TOML_DATETIME})) return Token::Number;
        if (s == SCE_TOML_OPERATOR) return Token::Operator;
    } else if (lexer == "sql") {
        if (in(s, {SCE_SQL_COMMENT, SCE_SQL_COMMENTLINE, SCE_SQL_COMMENTDOC, SCE_SQL_COMMENTLINEDOC}))
            return Token::Comment;
        if (s == SCE_SQL_WORD) return Token::Keyword;
        if (in(s, {SCE_SQL_STRING, SCE_SQL_CHARACTER})) return Token::String;
        if (s == SCE_SQL_NUMBER) return Token::Number;
        if (s == SCE_SQL_OPERATOR) return Token::Operator;
    } else if (lexer == "css") {
        if (s == SCE_CSS_COMMENT) return Token::Comment;
        if (in(s, {SCE_CSS_TAG, SCE_CSS_CLASS})) return Token::Keyword;
        if (s == SCE_CSS_IDENTIFIER) return Token::Preprocessor;
        if (in(s, {SCE_CSS_DOUBLESTRING, SCE_CSS_SINGLESTRING})) return Token::String;
        if (s == SCE_CSS_VALUE) return Token::Number;
        if (s == SCE_CSS_OPERATOR) return Token::Operator;
    } else if (lexer == "hypertext" || lexer == "xml") {
        if (s == SCE_H_COMMENT) return Token::Comment;
        if (s == SCE_H_TAG) return Token::Keyword;
        if (s == SCE_H_ATTRIBUTE) return Token::Preprocessor;
        if (in(s, {SCE_H_DOUBLESTRING, SCE_H_SINGLESTRING})) return Token::String;
        if (in(s, {SCE_H_NUMBER, SCE_H_ENTITY})) return Token::Number;
    }
    return Token::Default;
}

quint32 tokenColor(Token token, bool dark) {
    // Same palette as the code editor (GitHub light / VS Code dark).
    switch (token) {
    case Token::Comment: return dark ? 0x6A9955 : 0x6E7781;
    case Token::Keyword:
    case Token::Heading: return dark ? 0x569CD6 : 0xCF222E;
    case Token::Preprocessor: return dark ? 0xC586C0 : 0x8250DF;
    case Token::String: return dark ? 0xCE9178 : 0x0A3069;
    case Token::Number:
    case Token::Link: return dark ? 0xB5CEA8 : 0x0550AE;
    case Token::Operator:
    case Token::Emphasis:
    case Token::Default: return 0;
    }
    return 0;
}

std::vector<Token> highlight(QByteArrayView utf8, const Language& language) {
    if (!language.lexer || utf8.isEmpty()) return {};
    Scintilla::ILexer5* lexer = CreateLexer(language.lexer);
    if (!lexer) return {};
    if (language.keywords && *language.keywords) lexer->WordListSet(0, language.keywords);
    TextDocument doc(utf8);
    lexer->Lex(0, doc.Length(), 0, &doc);
    lexer->Release();
    std::vector<Token> tokens(size_t(utf8.size()));
    const std::vector<char>& styles = doc.styles();
    for (size_t i = 0; i < tokens.size(); ++i) tokens[i] = tokenForStyle(language.lexer, uchar(styles[i]));
    return tokens;
}

std::vector<Token> highlight(const QString& text, const Language& language) {
    if (!language.lexer || text.isEmpty()) return {};
    const QByteArray utf8 = text.toUtf8();
    const std::vector<Token> bytes = highlight(QByteArrayView(utf8), language);
    if (bytes.empty()) return {};
    // Byte tokens -> UTF-16 code unit tokens.
    std::vector<Token> units(size_t(text.size()));
    size_t b = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        units[size_t(i)] = b < bytes.size() ? bytes[b] : Token::Default;
        const char16_t c = text[i].unicode();
        if (c < 0x80) {
            b += 1;
        } else if (c < 0x800) {
            b += 2;
        } else if (QChar::isHighSurrogate(c) && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            b += 4;  // one code point, two UTF-16 units
            ++i;
            units[size_t(i)] = units[size_t(i - 1)];
        } else {
            b += 3;  // lone surrogates are encoded as U+FFFD
        }
    }
    return units;
}

}  // namespace plumacode
