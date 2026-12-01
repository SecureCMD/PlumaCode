// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// NF-07: what screen readers see. The editor (Scintilla, which has no accessibility of its own
// in Qt) gives its text in UTF-16 offsets, its caret and selections, lets them edit, and tells
// them about changes; every button, field and list of the window has a name with words.

#include <Scintilla.h>

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAccessible>
#include <QComboBox>
#include <QLineEdit>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

#include "app/SettingsStore.h"
#include "editor/EditorAccessible.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/FindBar.h"
#include "ui/FindInFilesPanel.h"
#include "ui/GoToLineBar.h"
#include "ui/MainWindow.h"

namespace {

class Window : public MainWindow {
protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
};

struct Event {
    QAccessible::Event type;
    int position = -1;
    QString text;
};
QList<Event> events;

void record(QAccessibleEvent* event) {
    Event e{event->type(), -1, {}};
    if (event->type() == QAccessible::TextInserted) {
        auto* inserted = static_cast<QAccessibleTextInsertEvent*>(event);
        e.position = inserted->changePosition();
        e.text = inserted->textInserted();
    } else if (event->type() == QAccessible::TextRemoved) {
        auto* removed = static_cast<QAccessibleTextRemoveEvent*>(event);
        e.position = removed->changePosition();
        e.text = removed->textRemoved();
    } else if (event->type() == QAccessible::TextCaretMoved || event->type() == QAccessible::TextSelectionChanged) {
        e.position = static_cast<QAccessibleTextCursorEvent*>(event)->cursorPosition();
    }
    events << e;
}

// "añ😀\n" then "segunda línea\n": the emoji is two UTF-16 units and four UTF-8 bytes.
const QString kText = QStringLiteral("añ😀\nsegunda línea\nend");

}  // namespace

class TestAccessibility : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("settings.jsonc")));
    }

    void theEditorText() {
        EditorView editor;
        editor.setContent(kText.toUtf8());
        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(&editor);
        QVERIFY(iface);
        QCOMPARE(iface->role(), QAccessible::EditableText);
        QVERIFY(iface->state().multiLine);
        QVERIFY(iface->state().editable);
        QAccessibleTextInterface* text = iface->textInterface();
        QVERIFY(text);
        QVERIFY(iface->editableTextInterface());

        QCOMPARE(text->characterCount(), kText.size());
        QCOMPARE(text->text(0, -1), kText);
        QCOMPARE(text->text(1, 4), QStringLiteral("ñ😀"));
        QCOMPARE(iface->text(QAccessible::Value), kText);

        // Lines, words and characters around an offset; offset 7 is in "segunda".
        int start = -1, end = -1;
        QCOMPARE(text->textAtOffset(7, QAccessible::LineBoundary, &start, &end), QStringLiteral("segunda línea\n"));
        QCOMPARE(start, 5);
        QCOMPARE(end, 19);
        QCOMPARE(text->textAtOffset(7, QAccessible::WordBoundary, &start, &end), QStringLiteral("segunda"));
        QCOMPARE(text->textAtOffset(14, QAccessible::WordBoundary, &start, &end), QStringLiteral("línea"));
        QCOMPARE(text->textAtOffset(2, QAccessible::CharBoundary, &start, &end), QStringLiteral("😀"));
        QCOMPARE(end - start, 2);
        QCOMPARE(text->textBeforeOffset(7, QAccessible::LineBoundary, &start, &end), QStringLiteral("añ😀\n"));
        QCOMPARE(text->textAfterOffset(7, QAccessible::LineBoundary, &start, &end), QStringLiteral("end"));
        QCOMPARE(text->textAfterOffset(20, QAccessible::LineBoundary, &start, &end), QString());
        QCOMPARE(start, -1);
    }

    void theCaretAndSelections() {
        EditorView editor;
        editor.setContent(kText.toUtf8());
        QAccessibleTextInterface* text = QAccessible::queryAccessibleInterface(&editor)->textInterface();

        editor.send(SCI_GOTOPOS, 7);  // after the emoji: bytes 1 + 2 + 4
        QCOMPARE(text->cursorPosition(), 4);
        text->setCursorPosition(5);  // the second line
        QCOMPARE(editor.send(SCI_GETCURRENTPOS), 8);
        QCOMPARE(text->selectionCount(), 0);

        text->setSelection(0, 5, 12);  // "segunda"
        QCOMPARE(text->selectionCount(), 1);
        QCOMPARE(QString::fromUtf8(editor.content().mid(editor.send(SCI_GETSELECTIONSTART),
                                                        editor.send(SCI_GETSELECTIONEND) - editor.send(SCI_GETSELECTIONSTART))),
                 QStringLiteral("segunda"));
        text->addSelection(13, 18);  // "línea"
        QCOMPARE(text->selectionCount(), 2);
        int start = -1, end = -1;
        text->selection(1, &start, &end);
        QCOMPARE(text->text(start, end), QStringLiteral("línea"));
        text->removeSelection(0);
        QCOMPARE(text->selectionCount(), 1);
        text->selection(0, &start, &end);
        QCOMPARE(text->text(start, end), QStringLiteral("línea"));
    }

    void editedByTheScreenReader() {
        EditorView editor;
        editor.setContent(kText.toUtf8());
        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(&editor);
        QAccessibleEditableTextInterface* edit = iface->editableTextInterface();
        edit->insertText(4, QStringLiteral("é"));
        QCOMPARE(QString::fromUtf8(editor.content()).left(6), QStringLiteral("añ😀é\n"));
        edit->replaceText(6, 13, QStringLiteral("primera"));
        QCOMPARE(QString::fromUtf8(editor.content()).mid(6, 13), QStringLiteral("primera línea"));
        edit->deleteText(0, 1);
        QCOMPARE(QString::fromUtf8(editor.content()).left(4), QStringLiteral("ñ😀é"));

        // Read-only: nothing changes.
        editor.send(SCI_SETREADONLY, 1);
        QVERIFY(iface->state().readOnly);
        QVERIFY(!iface->state().editable);
        const QByteArray before = editor.content();
        edit->insertText(0, QStringLiteral("x"));
        QCOMPARE(editor.content(), before);
    }

    // Screen readers hear what is typed and deleted, and where the caret goes.
    void changesAreAnnounced() {
        EditorAccessible::setAnnouncerForTesting(record);
        EditorView editor;
        editor.setContent(kText.toUtf8());
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        events.clear();

        editor.send(SCI_INSERTTEXT, 7, reinterpret_cast<sptr_t>("ü"));
        auto find = [](QAccessible::Event type) {
            return std::find_if(events.cbegin(), events.cend(), [type](const Event& e) { return e.type == type; });
        };
        auto inserted = find(QAccessible::TextInserted);
        QVERIFY(inserted != events.cend());
        QCOMPARE(inserted->position, 4);
        QCOMPARE(inserted->text, QStringLiteral("ü"));

        events.clear();
        editor.send(SCI_DELETERANGE, 1, 2);  // "ñ"
        auto removed = find(QAccessible::TextRemoved);
        QVERIFY(removed != events.cend());
        QCOMPARE(removed->position, 1);
        QCOMPARE(removed->text, QStringLiteral("ñ"));

        events.clear();
        editor.send(SCI_GOTOPOS, editor.send(SCI_POSITIONFROMLINE, 1));
        QTRY_VERIFY(find(QAccessible::TextCaretMoved) != events.cend());
        QCOMPARE(find(QAccessible::TextCaretMoved)->position, 5);

        events.clear();
        editor.send(SCI_SETSEL, 0, 1);
        QTRY_VERIFY(find(QAccessible::TextSelectionChanged) != events.cend());
        QCOMPARE(find(QAccessible::TextSelectionChanged)->position, 1);

        EditorAccessible::setAnnouncerForTesting(nullptr);
    }

    // Screen readers name the document by its tab, and say "edited" rather than "●".
    void theDocumentIsNamedByItsTab() {
        Window w;
        DocumentTab* tab = w.newDocument();
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        const QString name = tab->editor()->accessibleName();
        QVERIFY(!name.isEmpty());
        QCOMPARE(w.tabs()->tabBar()->accessibleTabName(w.tabs()->indexOf(tab)), name);
        tab->editor()->send(SCI_ADDTEXT, 1, reinterpret_cast<sptr_t>("x"));
        QTRY_COMPARE(tab->editor()->accessibleName(), QStringLiteral("%1, edited").arg(name));
        QVERIFY(!w.tabs()->tabBar()->accessibleTabName(w.tabs()->indexOf(tab)).contains(QStringLiteral("●")));
    }

    // Every button, field and list says what it is in words: not ".*", "Aa", "↑" or "✕".
    void everyControlHasAName() {
        Window w;
        w.newDocument();
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.findBar()->show();
        w.goToLineBar()->show();
        w.findInFilesPanel()->show();
        QStringList unnamed;
        const QList<QWidget*> widgets = w.findChildren<QWidget*>();
        for (QWidget* widget : widgets) {
            const bool control = qobject_cast<QAbstractButton*>(widget) || qobject_cast<QLineEdit*>(widget) ||
                                 qobject_cast<QComboBox*>(widget) || qobject_cast<QAbstractItemView*>(widget);
            // Hidden ones are not there for screen readers; a field's clear button is only for the mouse.
            if (!control || !widget->isVisibleTo(&w) || qobject_cast<QLineEdit*>(widget->parentWidget())) continue;
            QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(widget);
            const QString name = iface ? iface->text(QAccessible::Name) : QString();
            if (std::none_of(name.cbegin(), name.cend(), [](QChar c) { return c.isLetter(); }))
                unnamed << QStringLiteral("%1 \"%2\" in %3 (%4)")
                               .arg(QString::fromLatin1(widget->metaObject()->className()), name,
                                    QString::fromLatin1(widget->parentWidget()->metaObject()->className()),
                                    widget->objectName());
        }
        QVERIFY2(unnamed.isEmpty(), qPrintable(unnamed.join(QStringLiteral(", "))));
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestAccessibility)
#include "tst_accessibility.moc"
