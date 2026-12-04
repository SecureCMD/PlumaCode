// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// K-02: the letters marked with "&" (Alt+letter, or the letter alone in an open menu) choose
// one item each: no two items of a menu, nor two menus of the menu bar, nor two controls of a
// panel share one, in English and in Spanish.

#include <QAbstractButton>
#include <QAction>
#include <QColorDialog>
#include <QDir>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>

#include "app/Language.h"
#include "app/SettingsStore.h"
#include "ui/FindBar.h"
#include "ui/FindInFilesPanel.h"
#include "ui/GoToLineBar.h"
#include "ui/MainWindow.h"
#include "remote/Wsl.h"
#include "ui/DosFileDialog.h"
#include "ui/NewFileDialog.h"
#include "ui/RemoteDialogs.h"
#include "ui/ThemeEditor.h"

namespace {

// The marked letter of `text` ("Save &As…" -> "a"), or "" if none ("&&" is a plain "&").
QString mnemonic(const QString& text) {
    for (qsizetype i = 0; i + 1 < text.size(); ++i) {
        if (text[i] != u'&') continue;
        if (text[i + 1] == u'&') {
            ++i;
            continue;
        }
        return text[i + 1].toLower();
    }
    return {};
}

// "menu: letter shared by A and B" for each letter used twice among `texts`, or used by one of
// `taken` (letters of Qt's own widgets in the panel, which it chose itself).
QStringList clashes(const QString& where, const QStringList& texts, const QStringList& taken = {}) {
    QHash<QString, QString> seen;
    for (const QString& text : taken)
        if (const QString letter = mnemonic(text); !letter.isEmpty()) seen.insert(letter, text);
    QStringList out;
    for (const QString& text : texts) {
        const QString letter = mnemonic(text);
        if (letter.isEmpty()) continue;
        if (seen.contains(letter)) out << QStringLiteral("%1: \"%2\" in %3 and %4").arg(where, letter, seen[letter], text);
        else seen.insert(letter, text);
    }
    return out;
}

void walk(QMenu* menu, QStringList& problems) {
    emit menu->aboutToShow();  // menus that fill themselves when opened
    QStringList texts;
    for (QAction* action : menu->actions()) {
        if (action->isSeparator() || !action->isVisible()) continue;
        texts << action->text();
        if (action->menu()) walk(action->menu(), problems);
    }
    problems << clashes(menu->title(), texts);
}

QStringList windowProblems() {
    MainWindow w;
    QStringList problems;
    QStringList top;
    for (QAction* action : w.menuBar()->actions()) {
        top << action->text();
        if (action->menu()) walk(action->menu(), problems);
    }
    problems << clashes(QStringLiteral("menu bar"), top);
    // The panels: their buttons and the labels of their fields.
    for (QWidget* panel : {static_cast<QWidget*>(w.findBar()), static_cast<QWidget*>(w.goToLineBar()),
                           static_cast<QWidget*>(w.findInFilesPanel()), static_cast<QWidget*>(w.themeEditor())}) {
        // Qt's colour picker (in the theme editor) has its own letters: ours must not take them.
        QStringList texts;
        QStringList qts;
        auto isQts = [](const QWidget* w) {
            for (; w; w = w->parentWidget())
                if (qobject_cast<const QColorDialog*>(w)) return true;
            return false;
        };
        for (QAbstractButton* button : panel->findChildren<QAbstractButton*>()) (isQts(button) ? qts : texts) << button->text();
        for (QLabel* label : panel->findChildren<QLabel*>()) (isQts(label) ? qts : texts) << label->text();
        problems << clashes(QString::fromLatin1(panel->metaObject()->className()), texts, qts);
    }
    // The dialogs of PlumaCode's own (the system's open and save dialogs are not ours).
    ConnectDialog connect({QStringLiteral("server")});
    NewFileDialog newFile(QDir::tempPath());
    DosFileDialog dosOpen(DosFileDialog::Mode::OpenFiles, QString(), QDir::tempPath());
    DosFileDialog dosFolder(DosFileDialog::Mode::OpenFolder, QString(), QDir::tempPath());
    for (QWidget* dialog : {static_cast<QWidget*>(&connect), static_cast<QWidget*>(&newFile), static_cast<QWidget*>(&dosOpen),
                            static_cast<QWidget*>(&dosFolder)}) {
        QStringList texts;
        for (QAbstractButton* button : dialog->findChildren<QAbstractButton*>()) texts << button->text();
        for (QLabel* label : dialog->findChildren<QLabel*>()) texts << label->text();
        problems << clashes(QString::fromLatin1(dialog->metaObject()->className()), texts);
    }
    return problems;
}

}  // namespace

class TestMnemonics : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("settings.jsonc")));
        plumacode::remote::wsl::setAvailableForTesting(true);  // the WSL menus too, on any system
    }

    void english() {
        const QStringList problems = windowProblems();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
    }

    // Last: it installs the Spanish translations for the rest of the process.
    void spanish() {
        language::install(QStringLiteral("es"));
        const QStringList problems = windowProblems();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestMnemonics)
#include "tst_mnemonics.moc"
