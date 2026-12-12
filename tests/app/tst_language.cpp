// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// NF-09: the interface in English and Spanish. The language follows the system or the
// "language" setting; in Spanish no menu item is left in English, and Qt's own texts are
// translated too.

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>

#include "app/Language.h"
#include "app/SettingsStore.h"
#include "core/Settings.h"
#include "ui/MainWindow.h"

namespace {

class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
};

// Every menu item of the window, depth first, with the menus themselves.
QStringList menuTexts(QMainWindow& w) {
    QStringList texts;
    std::function<void(QMenu*)> walk = [&](QMenu* menu) {
        texts << menu->title();
        for (QAction* a : menu->actions()) {
            if (a->isSeparator()) continue;
            if (a->menu()) walk(a->menu());
            else texts << a->text();
        }
    };
    for (QAction* a : w.menuBar()->actions())
        if (a->menu()) walk(a->menu());
    return texts;
}

}  // namespace

class TestLanguage : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("settings.jsonc")));
    }

    void chosenFromTheSystemOrTheSettings() {
        using L = plumacode::Settings::Language;
        QCOMPARE(language::choose(L::System, {QStringLiteral("es-ES")}), QStringLiteral("es"));
        QCOMPARE(language::choose(L::System, {QStringLiteral("es_419")}), QStringLiteral("es"));
        QCOMPARE(language::choose(L::System, {QStringLiteral("en-GB"), QStringLiteral("es-ES")}), QStringLiteral("en"));
        // The first language PlumaCode has, in the system's order.
        QCOMPARE(language::choose(L::System, {QStringLiteral("fr-FR"), QStringLiteral("es-ES")}), QStringLiteral("es"));
        QCOMPARE(language::choose(L::System, {QStringLiteral("de-DE")}), QStringLiteral("en"));
        QCOMPARE(language::choose(L::System, {}), QStringLiteral("en"));
        QCOMPARE(language::choose(L::English, {QStringLiteral("es-ES")}), QStringLiteral("en"));
        QCOMPARE(language::choose(L::Spanish, {QStringLiteral("en-US")}), QStringLiteral("es"));
    }

    void theSetting() {
        QStringList problems;
        auto s = plumacode::Settings::fromJsonc(R"({"language": "es"})", plumacode::Settings::defaults(), &problems);
        QVERIFY(s && problems.isEmpty());
        QCOMPARE(s->language, plumacode::Settings::Language::Spanish);
        QCOMPARE(plumacode::Settings::defaults().language, plumacode::Settings::Language::System);
        s = plumacode::Settings::fromJsonc(R"({"language": "fr"})", plumacode::Settings::defaults(), &problems);
        QCOMPARE(s->language, plumacode::Settings::Language::System);
        QCOMPARE(problems, QStringList{QStringLiteral(R"("language" must be "system", "en" or "es")")});
        // Read on its own from the file, before any window.
        const QString path = dir_.filePath(QStringLiteral("other.jsonc"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("// mine\n{\"language\": \"en\",}\n");
        f.close();
        QCOMPARE(language::fromSettingsFile(path), plumacode::Settings::Language::English);
        QCOMPARE(language::fromSettingsFile(dir_.filePath(QStringLiteral("missing.jsonc"))),
                 plumacode::Settings::Language::System);
    }

    // Last: it installs the Spanish translations for the rest of the process.
    void everyMenuItemInSpanish() {
        Window english;
        const QStringList before = menuTexts(english);
        QVERIFY(before.contains(QStringLiteral("&File")));

        language::install(QStringLiteral("es"));
        Window spanish;
        const QStringList after = menuTexts(spanish);
        QCOMPARE(after.size(), before.size());
        QVERIFY(after.contains(QStringLiteral("&Archivo")));
        // The same in both languages: names, and what reads the same in Spanish.
        const QStringList same = {QStringLiteral("&Zoom"), QStringLiteral("LF (Unix, macOS)"), QStringLiteral("CRLF (Windows)"),
                                 QStringLiteral("&Bytes"), QStringLiteral("&Bits"), QStringLiteral("&Base64"), QStringLiteral("&zlib"), QStringLiteral("&gzip"),
                                 QStringLiteral("&xz"), QStringLiteral("&LZMA (.lzma)"),
                                 QStringLiteral("&ASCII"), QStringLiteral("&Latin-1"), QStringLiteral("&UTF-8"),
                                 QStringLiteral("&EBCDIC (037)"), QStringLiteral("&Git"), QStringLiteral("Bl&ame"),
                                 QStringLiteral("&Terminal")};
        QStringList untranslated;
        for (qsizetype i = 0; i < before.size(); ++i)
            if (before[i] == after[i] && !same.contains(before[i]) && !before[i].isEmpty()) untranslated << before[i];
        // The status bar's menus list languages and encodings by their names.
        untranslated.removeIf([](const QString& t) { return !t.contains(u' ') && !t.contains(u'&') && !t.endsWith(u'…'); });
        QVERIFY2(untranslated.isEmpty(), qPrintable(untranslated.join(QStringLiteral(" | "))));

        // Qt's own texts: standard buttons, the text field's menu.
        QCOMPARE(QCoreApplication::translate("QPlatformTheme", "Cancel"), QStringLiteral("Cancelar"));
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestLanguage)
#include "tst_language.moc"
