// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Lexilla highlighting outside Scintilla (core/SyntaxHighlighter).

#include <QTest>

#include "core/SyntaxHighlighter.h"

using plumacode::Token;

class TestSyntax : public QObject {
    Q_OBJECT

private slots:
    void languageNames();
    void cpp();
    void python();
    void json();
    void utf16Positions();
    void noLexerNoTokens();
    void randomTextInEveryLanguage();
};

void TestSyntax::languageNames() {
    QCOMPARE(QString::fromLatin1(LanguageRegistry::forName(QStringLiteral("c++")).lexer), QStringLiteral("cpp"));
    QCOMPARE(QString::fromLatin1(LanguageRegistry::forName(QStringLiteral("Python")).lexer), QStringLiteral("python"));
    QCOMPARE(QString::fromLatin1(LanguageRegistry::forName(QStringLiteral("yml")).lexer), QStringLiteral("yaml"));
    QVERIFY(LanguageRegistry::forName(QStringLiteral("no-such-language")).lexer == nullptr);
    QVERIFY(LanguageRegistry::forName(QString()).lexer == nullptr);
}

void TestSyntax::cpp() {
    const QString code = QStringLiteral("// hi\nint main() { return \"s\"; }\n");
    const auto tokens = plumacode::highlight(code, LanguageRegistry::forName(QStringLiteral("cpp")));
    QCOMPARE(qsizetype(tokens.size()), code.size());
    QCOMPARE(tokens[0], Token::Comment);
    QCOMPARE(tokens[size_t(code.indexOf(u"int"))], Token::Keyword);
    QCOMPARE(tokens[size_t(code.indexOf(u"return"))], Token::Keyword);
    QCOMPARE(tokens[size_t(code.indexOf(u'"'))], Token::String);
    QCOMPARE(tokens[size_t(code.indexOf(u"main"))], Token::Default);
}

void TestSyntax::python() {
    const QString code = QStringLiteral("def f():\n    return 42  # c\n");
    const auto tokens = plumacode::highlight(code, LanguageRegistry::forName(QStringLiteral("python")));
    QCOMPARE(tokens[0], Token::Keyword);
    QCOMPARE(tokens[size_t(code.indexOf(u"42"))], Token::Number);
    QCOMPARE(tokens[size_t(code.indexOf(u'#'))], Token::Comment);
}

// JS-01: true, false and null are keywords, and what follows them on the line keeps its
// colours (a minified file is one line); escapes stay in their string.
void TestSyntax::json() {
    const QString code = QStringLiteral("{\"a\": true, \"b\": null, \"c\": \"x\\u00f1y\", \"d\": 2.5, \"e\": \"https://a.b/c\"}");
    const auto tokens = plumacode::highlight(code, LanguageRegistry::forName(QStringLiteral("json")));
    QCOMPARE(tokens.size(), size_t(code.size()));
    QCOMPARE(tokens[size_t(code.indexOf(u"\"a\""))], Token::Keyword);  // a property name
    QCOMPARE(tokens[size_t(code.indexOf(u"true"))], Token::Keyword);
    QCOMPARE(tokens[size_t(code.indexOf(u"null"))], Token::Keyword);
    QCOMPARE(tokens[size_t(code.indexOf(u"\"x"))], Token::String);
    QCOMPARE(tokens[size_t(code.indexOf(u"\\u"))], Token::String);
    QCOMPARE(tokens[size_t(code.indexOf(u"2.5"))], Token::Number);
    QCOMPARE(tokens[size_t(code.indexOf(u"https"))], Token::Link);
    QCOMPARE(tokens[size_t(code.lastIndexOf(u'}'))], Token::Operator);
}

void TestSyntax::utf16Positions() {
    // Multi-byte characters before a token must not shift it.
    const QString code = QStringLiteral("x = \"ñ🎉\" # é\n");
    const auto tokens = plumacode::highlight(code, LanguageRegistry::forName(QStringLiteral("python")));
    QCOMPARE(qsizetype(tokens.size()), code.size());
    QCOMPARE(tokens[size_t(code.indexOf(u'#'))], Token::Comment);
    QCOMPARE(tokens[size_t(code.indexOf(u'"'))], Token::String);
}

void TestSyntax::noLexerNoTokens() {
    QVERIFY(plumacode::highlight(QStringLiteral("text"), LanguageRegistry::plainText()).empty());
}

// Lexers run on whatever the user types: they must terminate and cover every character.
void TestSyntax::randomTextInEveryLanguage() {
    const char* const names[] = {"cpp", "c", "js", "ts", "java", "go", "python", "rust", "sh",
                                 "sql", "md", "json", "yaml", "toml", "html", "xml", "css"};
    const QString pieces[] = {QStringLiteral("\""), QStringLiteral("'"), QStringLiteral("/*"), QStringLiteral("*/"),
                              QStringLiteral("//"), QStringLiteral("#"), QStringLiteral("<"), QStringLiteral(">"),
                              QStringLiteral("{"), QStringLiteral("}"), QStringLiteral("\n"), QStringLiteral("\\"),
                              QStringLiteral("`"), QStringLiteral("${"), QStringLiteral("x"), QStringLiteral("42"),
                              QStringLiteral(" "), QStringLiteral("\t"), QStringLiteral("é"), QStringLiteral("🎉"),
                              QStringLiteral("\r\n"), QStringLiteral("<!--"), QStringLiteral("\"\"\""),
                              QStringLiteral("r#\""), QStringLiteral("- "), QStringLiteral(": "), QStringLiteral("[")};
    quint64 state = 20261105;
    auto next = [&state] {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    };
    for (const char* name : names) {
        const Language language = LanguageRegistry::forName(QString::fromLatin1(name));
        QVERIFY2(language.lexer != nullptr, name);
        for (int i = 0; i < 300; ++i) {
            QString text;
            const int count = int(next() % 40);
            for (int k = 0; k < count; ++k) text += pieces[next() % std::size(pieces)];
            const auto tokens = plumacode::highlight(text, language);
            QCOMPARE(qsizetype(tokens.size()), text.isEmpty() ? 0 : text.size());
        }
    }
}

QTEST_APPLESS_MAIN(TestSyntax)
#include "tst_syntax.moc"
