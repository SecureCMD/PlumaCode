// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "core/LanguageRegistry.h"

#include <QFileInfo>
#include <QHash>

#include <algorithm>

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

const QHash<QString, Language>& bySuffix() {
    static const QHash<QString, Language> table = [] {
        const Language c{QStringLiteral("C"), "cpp", kCppKeywords};
        const Language cpp{QStringLiteral("C++"), "cpp", kCppKeywords};
        const Language js{QStringLiteral("JavaScript"), "cpp", kJsKeywords};
        const Language ts{QStringLiteral("TypeScript"), "cpp", kJsKeywords};
        const Language java{QStringLiteral("Java"), "cpp", kJavaKeywords};
        const Language go{QStringLiteral("Go"), "cpp", kGoKeywords};
        const Language py{QStringLiteral("Python"), "python", kPythonKeywords};
        const Language rs{QStringLiteral("Rust"), "rust", kRustKeywords};
        const Language sh{QStringLiteral("Shell"), "bash", kBashKeywords};
        const Language sql{QStringLiteral("SQL"), "sql", kSqlKeywords};
        const Language md{QStringLiteral("Markdown"), "markdown", ""};
        const Language json{QStringLiteral("JSON"), "json", ""};
        const Language yaml{QStringLiteral("YAML"), "yaml", ""};
        const Language toml{QStringLiteral("TOML"), "toml", ""};
        const Language html{QStringLiteral("HTML"), "hypertext", ""};
        const Language xml{QStringLiteral("XML"), "xml", ""};
        const Language css{QStringLiteral("CSS"), "css", ""};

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
        for (const char* s : {"sh", "bash", "zsh"}) t.insert(QString::fromLatin1(s), sh);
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
