// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/LanguageRegistry.h"

#include <QFileInfo>
#include <QHash>

#include <algorithm>
#include <cctype>

namespace {

constexpr const char* kCppKeywords =
    "alignas alignof auto bool break case catch char char8_t char16_t char32_t class const "
    "consteval constexpr constinit const_cast continue co_await co_return co_yield decltype "
    "default delete do double dynamic_cast else enum explicit export extern false float for "
    "friend goto if inline int long mutable namespace new noexcept nullptr operator private "
    "protected public register reinterpret_cast requires return short signed sizeof static "
    "static_assert static_cast struct switch template this thread_local throw true try typedef "
    "typeid typename union unsigned using virtual void volatile wchar_t while";

constexpr const char* kJsKeywords =
    "abstract any as async await boolean break case catch class const constructor continue "
    "debugger declare default delete do else enum export extends false finally for from "
    "function get if implements import in instanceof interface is keyof let module namespace "
    "never new null number object of package private protected public readonly require return "
    "set static string super switch symbol this throw true try type typeof undefined unknown "
    "var void while with yield";

constexpr const char* kJavaKeywords =
    "abstract assert boolean break byte case catch char class const continue default do double "
    "else enum extends false final finally float for goto if implements import instanceof int "
    "interface long native new null package private protected public record return sealed "
    "short static strictfp super switch synchronized this throw throws transient true try var "
    "void volatile while yield";

constexpr const char* kGoKeywords =
    "break case chan const continue default defer else fallthrough for func go goto if import "
    "interface map package range return select struct switch type var bool byte complex64 "
    "complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 "
    "uint32 uint64 uintptr true false iota nil any";

constexpr const char* kPythonKeywords =
    "False None True and as assert async await break class continue def del elif else except "
    "finally for from global if import in is lambda nonlocal not or pass raise return try "
    "while with yield match case";

constexpr const char* kRustKeywords =
    "as async await break const continue crate dyn else enum extern false fn for if impl in "
    "let loop match mod move mut pub ref return self Self static struct super trait true type "
    "unsafe use where while";

constexpr const char* kBashKeywords =
    "if then else elif fi case esac for select while until do done in function time coproc "
    "return exit export local readonly declare unset shift break continue source alias";

constexpr const char* kSqlKeywords =
    "select from where and or not insert into values update set delete create table drop alter "
    "index view join inner left right full outer on group by order having limit offset as "
    "distinct union all null is in like between exists case when then else end primary key "
    "foreign references default";

// The CSS lexer marks known properties (word list 0); the rest stay plain identifiers.
constexpr const char* kCssProperties =
    "align-content align-items align-self all animation animation-delay animation-direction "
    "animation-duration animation-fill-mode animation-iteration-count animation-name "
    "animation-play-state animation-timing-function appearance aspect-ratio backdrop-filter "
    "backface-visibility background background-attachment background-blend-mode background-clip "
    "background-color background-image background-origin background-position background-repeat "
    "background-size block-size border border-block border-bottom border-bottom-color "
    "border-bottom-left-radius border-bottom-right-radius border-bottom-style border-bottom-width "
    "border-collapse border-color border-image border-inline border-left border-left-color "
    "border-left-style border-left-width border-radius border-right border-right-color "
    "border-right-style border-right-width border-spacing border-style border-top border-top-color "
    "border-top-left-radius border-top-right-radius border-top-style border-top-width border-width "
    "bottom box-shadow box-sizing break-after break-before break-inside caption-side caret-color "
    "clear clip clip-path color color-scheme column-count column-gap column-rule column-span "
    "column-width columns contain container container-name container-type content "
    "content-visibility counter-increment counter-reset cursor direction display empty-cells "
    "filter flex flex-basis flex-direction flex-flow flex-grow flex-shrink flex-wrap float font "
    "font-family font-feature-settings font-kerning font-size font-stretch font-style "
    "font-variant font-variant-numeric font-weight gap grid grid-area grid-auto-columns "
    "grid-auto-flow grid-auto-rows grid-column grid-column-end grid-column-start grid-row "
    "grid-row-end grid-row-start grid-template grid-template-areas grid-template-columns "
    "grid-template-rows height hyphens image-rendering inline-size inset isolation "
    "justify-content justify-items justify-self left letter-spacing line-break line-height "
    "list-style list-style-image list-style-position list-style-type margin margin-block "
    "margin-bottom margin-inline margin-left margin-right margin-top mask max-block-size "
    "max-height max-inline-size max-width min-block-size min-height min-inline-size min-width "
    "mix-blend-mode object-fit object-position opacity order orphans outline outline-color "
    "outline-offset outline-style outline-width overflow overflow-wrap overflow-x overflow-y "
    "overscroll-behavior padding padding-block padding-bottom padding-inline padding-left "
    "padding-right padding-top page-break-after page-break-before perspective place-content "
    "place-items place-self pointer-events position quotes resize right rotate row-gap scale "
    "scroll-behavior scroll-margin scroll-padding scroll-snap-align scroll-snap-type "
    "scrollbar-color scrollbar-gutter scrollbar-width tab-size table-layout text-align "
    "text-align-last text-decoration text-decoration-color text-decoration-line "
    "text-decoration-style text-indent text-overflow text-rendering text-shadow text-transform "
    "text-underline-offset top touch-action transform transform-origin transform-style transition "
    "transition-delay transition-duration transition-property transition-timing-function "
    "translate unicode-bidi user-select vertical-align visibility white-space widows width "
    "will-change word-break word-spacing word-wrap writing-mode z-index zoom";

const QHash<QString, Language>& bySuffix() {
    static const QHash<QString, Language> table = [] {
        // Comment markers (E-04): the line comment when the language has one, else a block.
        constexpr const char* slashes = "//";
        constexpr const char* cOpen = "/*";
        constexpr const char* cClose = "*/";
        constexpr const char* xmlOpen = "<!--";
        constexpr const char* xmlClose = "-->";
        const Language c{QStringLiteral("C"), "cpp", kCppKeywords, slashes, cOpen, cClose};
        const Language cpp{QStringLiteral("C++"), "cpp", kCppKeywords, slashes, cOpen, cClose};
        const Language js{QStringLiteral("JavaScript"), "cpp", kJsKeywords, slashes, cOpen, cClose};
        const Language ts{QStringLiteral("TypeScript"), "cpp", kJsKeywords, slashes, cOpen, cClose};
        const Language java{QStringLiteral("Java"), "cpp", kJavaKeywords, slashes, cOpen, cClose};
        const Language go{QStringLiteral("Go"), "cpp", kGoKeywords, slashes, cOpen, cClose};
        const Language py{QStringLiteral("Python"), "python", kPythonKeywords, "#"};
        const Language rs{QStringLiteral("Rust"), "rust", kRustKeywords, slashes, cOpen, cClose};
        const Language sh{QStringLiteral("Shell"), "bash", kBashKeywords, "#"};
        const Language sql{QStringLiteral("SQL"), "sql", kSqlKeywords, "--", cOpen, cClose};
        const Language md{QStringLiteral("Markdown"), "markdown", "", nullptr, xmlOpen, xmlClose};
        // JSON has no comments, but JSONC (settings files) has; "//" is what editors use.
        const Language json{QStringLiteral("JSON"), "json", "false null true", slashes, cOpen, cClose};
        const Language yaml{QStringLiteral("YAML"), "yaml", "true false yes no null on off True False Null", "#"};
        const Language toml{QStringLiteral("TOML"), "toml", "true false inf nan", "#"};
        const Language html{QStringLiteral("HTML"), "hypertext", "", nullptr, xmlOpen, xmlClose};
        const Language xml{QStringLiteral("XML"), "xml", "", nullptr, xmlOpen, xmlClose};
        const Language css{QStringLiteral("CSS"), "css", kCssProperties, nullptr, cOpen, cClose};

        QHash<QString, Language> t;
        for (const char* s : {"c", "h"}) t.insert(QString::fromLatin1(s), c);
        for (const char* s : {"cc", "cpp", "cxx", "hpp", "hh", "hxx", "ipp", "mm", "m"})
            t.insert(QString::fromLatin1(s), cpp);
        for (const char* s : {"js", "mjs", "cjs", "jsx"}) t.insert(QString::fromLatin1(s), js);
        for (const char* s : {"ts", "mts", "cts", "tsx"}) t.insert(QString::fromLatin1(s), ts);
        t.insert(QStringLiteral("java"), java);
        t.insert(QStringLiteral("go"), go);
        for (const char* s : {"py", "pyw", "pyi"}) t.insert(QString::fromLatin1(s), py);
        t.insert(QStringLiteral("rs"), rs);
        // Dot files without another extension ("~/.zshrc") have it as their suffix.
        for (const char* s : {"sh", "bash", "zsh", "ksh", "bashrc", "zshrc", "profile", "bash_profile", "zprofile"})
            t.insert(QString::fromLatin1(s), sh);
        t.insert(QStringLiteral("sql"), sql);
        for (const char* s : {"md", "markdown"}) t.insert(QString::fromLatin1(s), md);
        for (const char* s : {"json", "jsonc"}) t.insert(QString::fromLatin1(s), json);
        for (const char* s : {"yaml", "yml"}) t.insert(QString::fromLatin1(s), yaml);
        t.insert(QStringLiteral("toml"), toml);
        for (const char* s : {"html", "htm"}) t.insert(QString::fromLatin1(s), html);
        for (const char* s : {"xml", "svg", "plist", "xsd", "xsl"}) t.insert(QString::fromLatin1(s), xml);
        t.insert(QStringLiteral("css"), css);
        return t;
    }();
    return table;
}

}  // namespace

Language LanguageRegistry::plainText() {
    return Language{QStringLiteral("Plain Text"), nullptr, ""};
}

Language LanguageRegistry::forPath(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return bySuffix().value(suffix, plainText());
}

Language LanguageRegistry::forFile(const QString& path, QByteArrayView firstLine) {
    Language language = forPath(path);
    if (language.lexer != nullptr || !firstLine.startsWith("#!")) return language;
    // "#!/usr/bin/env -S python3 -u" → "python3"; "#!/bin/bash" → "bash".
    const QList<QByteArray> words = firstLine.mid(2).trimmed().toByteArray().split(' ');
    QByteArray program;
    for (const QByteArray& word : words) {
        if (word.isEmpty() || word.startsWith('-')) continue;
        program = word.mid(word.lastIndexOf('/') + 1);
        if (program != "env") break;
    }
    if (program == "env") return language;
    static const QHash<QByteArray, QString> interpreters{
        {"sh", QStringLiteral("sh")},      {"bash", QStringLiteral("sh")},  {"zsh", QStringLiteral("sh")},
        {"ksh", QStringLiteral("sh")},     {"dash", QStringLiteral("sh")},  {"python", QStringLiteral("py")},
        {"node", QStringLiteral("js")},    {"deno", QStringLiteral("ts")},  {"bun", QStringLiteral("js")},
    };
    QByteArray base = program;
    while (!base.isEmpty() && (std::isdigit(static_cast<unsigned char>(base.back())) || base.back() == '.'))
        base.chop(1);  // python3.12 → python
    const QString suffix = interpreters.value(base);
    return suffix.isEmpty() ? language : bySuffix().value(suffix, language);
}

Language LanguageRegistry::forName(const QString& name) {
    static const QHash<QString, QString> aliases{
        {QStringLiteral("c++"), QStringLiteral("cpp")},        {QStringLiteral("cplusplus"), QStringLiteral("cpp")},
        {QStringLiteral("objc"), QStringLiteral("m")},          {QStringLiteral("objective-c"), QStringLiteral("m")},
        {QStringLiteral("javascript"), QStringLiteral("js")},  {QStringLiteral("node"), QStringLiteral("js")},
        {QStringLiteral("typescript"), QStringLiteral("ts")},  {QStringLiteral("python"), QStringLiteral("py")},
        {QStringLiteral("python3"), QStringLiteral("py")},     {QStringLiteral("rust"), QStringLiteral("rs")},
        {QStringLiteral("golang"), QStringLiteral("go")},      {QStringLiteral("shell"), QStringLiteral("sh")},
        {QStringLiteral("console"), QStringLiteral("sh")},     {QStringLiteral("shellscript"), QStringLiteral("sh")},
        {QStringLiteral("jsonc"), QStringLiteral("json")},     {QStringLiteral("markdown"), QStringLiteral("md")},
        {QStringLiteral("xhtml"), QStringLiteral("html")},
    };
    const QString key = name.trimmed().toLower();
    if (key.isEmpty()) return plainText();
    return bySuffix().value(aliases.value(key, key), plainText());
}

QList<Language> LanguageRegistry::all() {
    QList<Language> list;
    for (const Language& language : bySuffix()) {
        const bool seen = std::any_of(list.cbegin(), list.cend(), [&](const Language& l) { return l.name == language.name; });
        if (!seen) list.append(language);
    }
    std::sort(list.begin(), list.end(), [](const Language& a, const Language& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    list.prepend(plainText());
    return list;
}
