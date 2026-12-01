// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MD-04 / F-03: a file opened in the Markdown view and saved again is byte-identical, whatever
// was done in between (cursor moves, mode switches, painting, edits that were undone), and an
// edit changes exactly the edited bytes.

#include <QInputMethodEvent>
#include <QRandomGenerator>
#include <QTest>
#include <QTextBlock>

#include "TestSupport.h"
#include "core/TextFile.h"
#include "markdown/MdLayout.h"

using namespace testsupport;
using plumamd::MarkdownView;

class TestFidelity : public QObject {
    Q_OBJECT

private slots:
    void init();
    void openSave_data();
    void openSave();
    void specExamplesOpenAndSaveUnchanged();
    void interactionsDoNotChangeTheFile();
    void editsChangeOnlyTheEditedBytes();

private:
    QByteArray openAndSave(const QByteArray& bytes, const std::function<void(MarkdownView&)>& actions = {});

    QTemporaryDir dir_;
};

void TestFidelity::init() {
    QVERIFY(dir_.isValid());
}

QByteArray TestFidelity::openAndSave(const QByteArray& bytes, const std::function<void(MarkdownView&)>& actions) {
    const QString in = dir_.filePath(QStringLiteral("in.md"));
    const QString out = dir_.filePath(QStringLiteral("out.md"));
    if (!writeFile(in, bytes)) return "<write failed>";
    MarkdownView view;
    prepare(view);
    if (!view.openFile(in)) return "<open failed>";
    paintNow(view);
    if (actions) actions(view);
    QString error;
    if (!view.saveFile(out, &error)) return "<save failed: " + error.toUtf8() + ">";
    return readFile(out);
}

void TestFidelity::openSave_data() {
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("sample") << readFile(dataPath(QStringLiteral("sample.md")));
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("no final newline") << QByteArray("# Title\n\ntext");
    QTest::newRow("blank lines") << QByteArray("\n\n\na\n\n\n");
    QTest::newRow("CRLF") << QByteArray("# Title\r\n\r\n- [ ] task\r\n| a | b |\r\n|---|---|\r\n");
    QTest::newRow("CR") << QByteArray("a\rb\r");
    QTest::newRow("UTF-8 BOM") << QByteArray("\xEF\xBB\xBF# T\xC3\xADtulo\n");
    QTest::newRow("UTF-16 LE") << QByteArray("\xFF\xFE#\0 \0a\0\n\0", 10);
    QTest::newRow("Latin-1") << QByteArray("Caf\xE9 **fuerte**\r\n");
    QTest::newRow("tabs and trailing spaces") << QByteArray("-\tlist  \n\tcode\t\nline with two spaces  \n");
    QTest::newRow("non-breaking spaces") << QByteArray("a\xC2\xA0" "b **c\xC2\xA0**\n");
    QTest::newRow("zero width and BOM chars") << QByteArray("a\xE2\x80\x8B" "b\xEF\xBB\xBF" "c\n");
    QTest::newRow("combining and emoji") << QByteArray("e\xCC\x81 \xF0\x9F\x8E\x89 \xE6\x97\xA5\n");
    QTest::newRow("markers everywhere") << QByteArray("**a** _b_ ~~c~~ `d` [e](f) ![g](h) <i> &amp; \\*\n");
}

void TestFidelity::openSave() {
    QFETCH(QByteArray, bytes);
    QCOMPARE(openAndSave(bytes), bytes);
}

void TestFidelity::specExamplesOpenAndSaveUnchanged() {
    // Every Markdown snippet of the CommonMark spec, in one view (reopened per example).
    QFile spec(QStringLiteral(PLUMAMD_COMMONMARK_SPEC));
    QVERIFY2(spec.open(QIODevice::ReadOnly), "CommonMark spec file missing");
    const QList<QByteArray> lines = spec.readAll().split('\n');
    const QByteArray fence(32, '`');
    const QString in = dir_.filePath(QStringLiteral("example.md"));
    const QString out = dir_.filePath(QStringLiteral("example-out.md"));
    MarkdownView view;
    prepare(view);
    int examples = 0;
    QByteArray markdown;
    bool inExample = false;
    for (const QByteArray& line : lines) {
        if (!inExample && line.startsWith(fence + " example")) {
            inExample = true;
            markdown.clear();
        } else if (inExample && line == ".") {
            inExample = false;
            markdown.replace("\xE2\x86\x92", "\t");  // the spec writes tabs as →
            QVERIFY(writeFile(in, markdown));
            QVERIFY(view.openFile(in));
            paintNow(view);
            view.setSourceMode(true);
            view.setSourceMode(false);
            QVERIFY(view.saveFile(out));
            QVERIFY2(readFile(out) == markdown, qPrintable(QStringLiteral("example %1 changed").arg(examples + 1)));
            ++examples;
        } else if (inExample) {
            markdown += line + '\n';
        }
    }
    QCOMPARE(examples, 652);
}

void TestFidelity::interactionsDoNotChangeTheFile() {
    // Independent of how the data file was checked out (LF or CRLF).
    QByteArray original = readFile(dataPath(QStringLiteral("sample.md")));
    original.replace("\r\n", "\n");
    QByteArray crlf = original;
    crlf.replace("\n", "\r\n");
    for (const QByteArray& bytes : {original, QByteArray("\xEF\xBB\xBF") + crlf}) {
        const QByteArray saved = openAndSave(bytes, [](MarkdownView& view) {
            QTextDocument* doc = view.document();
            // Visit every line, in both modes.
            for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) placeCursor(view, b.position());
            view.setSourceMode(true);
            paintNow(view);
            view.setSourceMode(false);
            paintNow(view);
            // Toggle every task twice.
            for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
                if (view.mdLayout()->lineInfo(b.blockNumber())->task) {
                    view.toggleTask(b.blockNumber());
                    view.toggleTask(b.blockNumber());
                }
            }
            // Type, then undo.
            placeCursor(view, doc->findBlockByNumber(2).position());
            view.insertPlainText(QStringLiteral("typed **text**\n"));
            doc->undo();
            // An IME composition that is cancelled.
            QInputMethodEvent preedit(QStringLiteral("´"), {});
            QApplication::sendEvent(&view, &preedit);
            QInputMethodEvent cancel;
            QApplication::sendEvent(&view, &cancel);
            // Select all and move around.
            view.selectAll();
            paintNow(view);
            view.moveCursor(QTextCursor::End);
            paintNow(view);
        });
        QCOMPARE(saved, bytes);
    }
}

void TestFidelity::editsChangeOnlyTheEditedBytes() {
    // CRLF + BOM file: an inserted line must come out with CRLF and the BOM kept.
    const QByteArray original("\xEF\xBB\xBF# T\r\n\r\n- [ ] a\r\n- [x] b\r\n");
    QRandomGenerator rng(20261107);
    for (int i = 0; i < 30; ++i) {
        const QString insertion = i % 2 ? QStringLiteral("x") : QStringLiteral("new\nline");
        int position = 0;
        QString expectedText;
        const QByteArray saved = openAndSave(original, [&](MarkdownView& view) {
            position = int(rng.bounded(view.document()->characterCount()));
            QTextCursor c(view.document());
            c.setPosition(position);
            c.insertText(insertion);
            paintNow(view);
            expectedText = view.text();
        });
        auto format = plumacode::decodeText(original).format;
        QString text = plumacode::decodeText(original).text;
        text.insert(position, insertion);
        QCOMPARE(expectedText, text);
        QCOMPARE(saved, plumacode::encodeText(text, format).value());
    }
    // Toggling a checkbox changes exactly one byte.
    const QByteArray toggled = openAndSave(original, [](MarkdownView& view) { view.toggleTask(2); });
    QCOMPARE(toggled.size(), original.size());
    int diff = 0;
    for (int i = 0; i < original.size(); ++i) diff += original[i] != toggled[i];
    QCOMPARE(diff, 1);
}

QTEST_MAIN(TestFidelity)
#include "tst_fidelity.moc"
