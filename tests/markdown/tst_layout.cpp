// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Interaction tests of the live-preview layout: click <-> cursor, keyboard navigation,
// checkboxes, IME, and the incremental cache staying consistent through edits.

#include <QInputMethodEvent>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QTest>
#include <QTextBlock>

#include "TestSupport.h"
#include "markdown/MdLayout.h"

using namespace testsupport;
using plumamd::LineKind;
using plumamd::MarkdownView;

class TestLayout : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void consistentAfterOpen();
    void hitTestRoundTrip_data();
    void hitTestRoundTrip();
    void downArrowVisitsEveryLine();
    void upArrowVisitsEveryLine();
    void clickingACheckboxTogglesIt();
    void checkboxToggleIsOneUndoableCharacter();
    void imeCompositionCommits();
    void typingAndUndo();
    void typingAFenceReclassifiesTheFollowingLines();
    void enterAtTheStartOfALaidOutHeading();
    void randomEdits();
    void randomStructuralEditsOnAMultiChunkDocument();
    void hitTestOnBlockElements_data();
    void hitTestOnBlockElements();
    void frontMatterFoldsAndUnfolds();
    void randomEditsOnBlockElements();
    void appendingToAnOpenBlockAtTheEnd();
    void editInsideASurrogatePair();
    void themesChangeColoursSpacingAndWidth();
    void colourCodesOnTheirColour();

private:
    // Applies random edits; returns the first operation after which the cache is inconsistent.
    int applyRandomEdits(quint32 seed, int operations, const QStringList& snippets, QString* why);

    MarkdownView* view_ = nullptr;
    QTextDocument* doc_ = nullptr;
    QString original_;
};

void TestLayout::init() {
    view_ = new MarkdownView;
    prepare(*view_);
    QVERIFY(view_->openFile(dataPath(QStringLiteral("sample.md"))));
    QApplication::processEvents();
    doc_ = view_->document();
    original_ = view_->text();
}

void TestLayout::cleanup() {
    delete view_;
    view_ = nullptr;
}

void TestLayout::consistentAfterOpen() {
    QString why;
    QCOMPARE(view_->mdLayout()->verifyConsistency(&why), 0);
    QCOMPARE(view_->mdLayout()->lineInfo(0)->kind, LineKind::Heading);
}

void TestLayout::hitTestRoundTrip_data() {
    QTest::addColumn<bool>("source");
    QTest::newRow("live preview") << false;
    QTest::newRow("source") << true;
}

// The cursor rectangle of a position maps back (hit test) to the same line.
void TestLayout::hitTestRoundTrip() {
    QFETCH(bool, source);
    view_->setSourceMode(source);
    for (QTextBlock b = doc_->begin(); b.isValid(); b = b.next()) {
        placeCursor(*view_, b.position() + std::min(2, b.length() - 1));
        view_->ensureCursorVisible();
        QApplication::processEvents();
        const QRect r = view_->cursorRect();
        const QPointF point = QPointF(r.center()) + QPointF(view_->horizontalScrollBar()->value(),
                                                            view_->verticalScrollBar()->value());
        const int hit = view_->mdLayout()->hitTest(point, Qt::FuzzyHit);
        QVERIFY2(doc_->findBlock(hit).blockNumber() == b.blockNumber(),
                 qPrintable(QStringLiteral("line %1 hit line %2").arg(b.blockNumber()).arg(doc_->findBlock(hit).blockNumber())));
    }
}

void TestLayout::downArrowVisitsEveryLine() {
    placeCursor(*view_, 0);
    int last = 0;
    for (int step = 0; step < doc_->blockCount() * 3; ++step) {
        view_->moveCursor(QTextCursor::Down);
        QApplication::processEvents();
        const int n = view_->textCursor().blockNumber();
        QVERIFY2(n >= last, "the cursor moved backwards");
        last = n;
    }
    QCOMPARE(last, doc_->blockCount() - 1);
}

void TestLayout::upArrowVisitsEveryLine() {
    view_->moveCursor(QTextCursor::End);
    int last = doc_->blockCount() - 1;
    for (int step = 0; step < doc_->blockCount() * 3; ++step) {
        view_->moveCursor(QTextCursor::Up);
        QApplication::processEvents();
        const int n = view_->textCursor().blockNumber();
        QVERIFY2(n <= last, "the cursor moved forwards");
        last = n;
    }
    QCOMPARE(last, 0);
}

void TestLayout::clickingACheckboxTogglesIt() {
    int task = -1;
    for (QTextBlock b = doc_->begin(); b.isValid() && task < 0; b = b.next())
        if (view_->mdLayout()->lineInfo(b.blockNumber())->task) task = b.blockNumber();
    QVERIFY(task >= 0);
    placeCursor(*view_, 0);  // keep the task line inactive: the checkbox is drawn
    const QTextBlock block = doc_->findBlockByNumber(task);
    view_->ensureCursorVisible();
    paintNow(*view_);
    // Find the checkbox inside the line's rectangle.
    const QRectF rect = view_->mdLayout()->blockBoundingRect(block);
    QPointF target;
    for (qreal x = rect.left(); x < rect.left() + 40 && target.isNull(); x += 1)
        if (view_->mdLayout()->taskBlockAt(QPointF(x, rect.center().y())) == task) target = QPointF(x, rect.center().y());
    QVERIFY2(!target.isNull(), "no checkbox found");
    const QPoint viewportPoint = (target - QPointF(view_->horizontalScrollBar()->value(),
                                                   view_->verticalScrollBar()->value())).toPoint();
    const bool before = view_->mdLayout()->lineInfo(task)->taskChecked;
    QTest::mouseClick(view_->viewport(), Qt::LeftButton, {}, viewportPoint);
    QApplication::processEvents();
    QCOMPARE(view_->mdLayout()->lineInfo(task)->taskChecked, !before);
}

void TestLayout::checkboxToggleIsOneUndoableCharacter() {
    int task = -1;
    for (QTextBlock b = doc_->begin(); b.isValid() && task < 0; b = b.next())
        if (b.text().startsWith(QLatin1String("- [ ]"))) task = b.blockNumber();
    QVERIFY(task >= 0);
    const QString before = view_->text();
    view_->toggleTask(task);
    const QString after = view_->text();
    QCOMPARE(after.size(), before.size());
    int diff = 0;
    for (qsizetype i = 0; i < before.size(); ++i) diff += before.at(i) != after.at(i);
    QCOMPARE(diff, 1);
    doc_->undo();
    QCOMPARE(view_->text(), before);
}

void TestLayout::imeCompositionCommits() {
    placeCursor(*view_, doc_->lastBlock().position());
    QInputMethodEvent preedit(QStringLiteral("´"), {});
    QApplication::sendEvent(view_, &preedit);
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("á"));
    QApplication::sendEvent(view_, &commit);
    QVERIFY(doc_->lastBlock().text().startsWith(QStringLiteral("á")));
    doc_->undo();
    QCOMPARE(view_->text(), original_);
}

void TestLayout::typingAndUndo() {
    placeCursor(*view_, doc_->findBlockByNumber(2).position());
    view_->insertPlainText(QStringLiteral("Typed **live** text\n"));
    QVERIFY(view_->text().contains(QStringLiteral("Typed **live** text")));
    const plumamd::LineInfo* typed = view_->mdLayout()->lineInfo(2);
    QVERIFY(typed->roles.at(6) & plumamd::RoleMarker);  // the first '*'
    QVERIFY(typed->roles.at(8) & plumamd::RoleBold);
    doc_->undo();
    QCOMPARE(view_->text(), original_);
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
}

void TestLayout::typingAFenceReclassifiesTheFollowingLines() {
    placeCursor(*view_, doc_->findBlockByNumber(5).position());
    view_->insertPlainText(QStringLiteral("```\ninside a new fence\n"));
    QCOMPARE(view_->mdLayout()->lineInfo(6)->kind, LineKind::Code);
    QCOMPARE(view_->mdLayout()->lineInfo(7)->kind, LineKind::Code);  // the old heading is code now
    doc_->undo();
    QCOMPARE(view_->mdLayout()->lineInfo(5)->kind, LineKind::Heading);
    QCOMPARE(view_->text(), original_);
}

// Enter at the start of a laid-out line moves its text to another QTextBlock.
void TestLayout::enterAtTheStartOfALaidOutHeading() {
    const QTextBlock heading = doc_->findBlockByNumber(5);  // "## Formatting"
    placeCursor(*view_, doc_->lastBlock().position());
    paintNow(*view_);
    QTextCursor c(heading);
    c.insertText(QStringLiteral("\n"));
    paintNow(*view_);
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
    QCOMPARE(view_->mdLayout()->lineInfo(6)->kind, LineKind::Heading);
}

int TestLayout::applyRandomEdits(quint32 seed, int operations, const QStringList& snippets, QString* why) {
    QRandomGenerator rng(seed);
    for (int op = 0; op < operations; ++op) {
        QTextCursor c(doc_);
        c.setPosition(int(rng.bounded(doc_->characterCount())));
        const int kind = int(rng.bounded(5));
        if (kind == 1 && rng.bounded(2) == 0) c.movePosition(QTextCursor::StartOfBlock);
        if (kind <= 1 && rng.bounded(6) == 0) c.movePosition(QTextCursor::End);  // open blocks at the end
        switch (kind) {
        case 0:
        case 1: {
            const QString snippet = snippets.at(int(rng.bounded(snippets.size())));
            c.insertText(snippet);
            break;
        }
        case 2:
            c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, int(rng.bounded(1, 20)));
            c.removeSelectedText();
            break;
        case 3: doc_->undo(); break;
        case 4: doc_->redo(); break;
        }
        view_->setTextCursor(c);  // also moves the active range
        if (op % 7 == 0) paintNow(*view_);
        QApplication::processEvents();
        if (view_->mdLayout()->verifyConsistency(why) != 0) return op;
    }
    return -1;
}

void TestLayout::randomEdits() {
    const QStringList snippets{QStringLiteral("x"),         QStringLiteral("\n"),        QStringLiteral("```"),
                               QStringLiteral("# "),        QStringLiteral("| a | b |"), QStringLiteral("|---|---|"),
                               QStringLiteral("- [ ] "),    QStringLiteral("**b**"),     QStringLiteral("\n\n")};
    QString why;
    const int failure = applyRandomEdits(20261104, 300, snippets, &why);
    QVERIFY2(failure < 0, qPrintable(QStringLiteral("edit %1: %2").arg(failure).arg(why)));
}

// Several parse chunks, and edits that change the block structure far away (fences, quotes,
// lists, link reference definitions).
void TestLayout::randomStructuralEditsOnAMultiChunkDocument() {
    QString big;
    for (int i = 0; i < 10; ++i) big += original_ + QStringLiteral("\n[ref%1]: https://example.com/%1\n\n").arg(i);
    view_->setPlainText(big);
    QApplication::processEvents();
    {
        QString why;
        QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(QStringLiteral("after setPlainText: ") + why));
    }
    const QStringList snippets{
        QStringLiteral("x"),        QStringLiteral("\n"),              QStringLiteral("```"),
        QStringLiteral("~~~\n"),    QStringLiteral("> "),              QStringLiteral("- "),
        QStringLiteral("1. "),      QStringLiteral("    "),            QStringLiteral("\n\n"),
        QStringLiteral("[ref3]"),   QStringLiteral("[ref3]: /new\n"),  QStringLiteral("<div>\n"),
        QStringLiteral("\n---\n"),  QStringLiteral("===\n"),           QStringLiteral("| a | b |\n|---|---|\n"),
        QStringLiteral("*em* "),    QStringLiteral("`")};
    QString why;
    const int failure = applyRandomEdits(20261105, 600, snippets, &why);
    QVERIFY2(failure < 0, qPrintable(QStringLiteral("edit %1: %2").arg(failure).arg(why)));
}

void TestLayout::hitTestOnBlockElements_data() {
    QTest::addColumn<QString>("file");
    QTest::newRow("lists, code, tables") << QStringLiteral("elements.md");
    QTest::newRow("front matter") << QStringLiteral("frontmatter.md");
}

// Click <-> cursor on lists (hidden prefixes, drawn bullets), highlighted code and tables.
void TestLayout::hitTestOnBlockElements() {
    QFETCH(QString, file);
    QVERIFY(view_->openFile(dataPath(file)));
    QApplication::processEvents();
    for (QTextBlock b = doc_->begin(); b.isValid(); b = b.next()) {
        placeCursor(*view_, b.position() + std::min(6, b.length() - 1));
        view_->ensureCursorVisible();
        QApplication::processEvents();
        const QRect r = view_->cursorRect();
        const QPointF point = QPointF(r.center()) + QPointF(view_->horizontalScrollBar()->value(),
                                                            view_->verticalScrollBar()->value());
        const int hit = view_->mdLayout()->hitTest(point, Qt::FuzzyHit);
        QVERIFY2(doc_->findBlock(hit).blockNumber() == b.blockNumber(),
                 qPrintable(QStringLiteral("line %1 hit line %2").arg(b.blockNumber()).arg(doc_->findBlock(hit).blockNumber())));
    }
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
}

void TestLayout::frontMatterFoldsAndUnfolds() {
    QVERIFY(view_->openFile(dataPath(QStringLiteral("frontmatter.md"))));
    view_->moveCursor(QTextCursor::End);  // outside the front matter: drawn as "Properties"
    paintNow(*view_);
    plumamd::MdLayout* layout = view_->mdLayout();
    const QTextBlock header = doc_->findBlockByNumber(0);
    const QTextBlock firstField = doc_->findBlockByNumber(1);
    QVERIFY(layout->blockBoundingRect(firstField).height() > 0);

    auto clickHeader = [&] {
        const QRectF rect = layout->blockBoundingRect(header);
        const QPointF point(rect.left() + 20, rect.center().y());
        QVERIFY(layout->frontMatterHeaderAt(point));
        const QPoint viewportPoint = (point - QPointF(view_->horizontalScrollBar()->value(),
                                                      view_->verticalScrollBar()->value())).toPoint();
        QTest::mouseClick(view_->viewport(), Qt::LeftButton, {}, viewportPoint);
        QApplication::processEvents();
        paintNow(*view_);
    };
    const QString before = view_->text();
    clickHeader();
    QVERIFY(layout->frontMatterFolded());
    QCOMPARE(view_->text(), before);  // folding never edits the text
    QCOMPARE(layout->blockBoundingRect(firstField).height(), 0.0);
    clickHeader();
    QVERIFY(!layout->frontMatterFolded());
    QVERIFY(layout->blockBoundingRect(firstField).height() > 0);

    // Folded, then the cursor enters: the YAML is shown as source for editing.
    clickHeader();
    placeCursor(*view_, firstField.position());
    paintNow(*view_);
    QVERIFY(layout->blockBoundingRect(firstField).height() > 0);
    QVERIFY(!layout->frontMatterHeaderAt(layout->blockBoundingRect(header).center()));
    QString why;
    QVERIFY2(layout->verifyConsistency(&why) == 0, qPrintable(why));
}

void TestLayout::randomEditsOnBlockElements() {
    QString text = QString::fromUtf8(readFile(dataPath(QStringLiteral("frontmatter.md"))));
    text += QString::fromUtf8(readFile(dataPath(QStringLiteral("elements.md"))));
    view_->setPlainText(text);
    QApplication::processEvents();
    const QStringList snippets{
        QStringLiteral("x"),      QStringLiteral("\n"),       QStringLiteral("---\n"),   QStringLiteral("```cpp\n"),
        QStringLiteral("```\n"),  QStringLiteral("  - "),     QStringLiteral("1. "),     QStringLiteral("- [ ] "),
        QStringLiteral("> "),     QStringLiteral("| a |\n"),  QStringLiteral("/* "),     QStringLiteral("\""),
        QStringLiteral("key: v\n"), QStringLiteral("    ")};
    QString why;
    const int failure = applyRandomEdits(20261106, 400, snippets, &why);
    QVERIFY2(failure < 0, qPrintable(QStringLiteral("edit %1: %2").arg(failure).arg(why)));
}

// Regression: a chunk that reaches the end of the document can end with blocks still open
// (here a list); text appended after it must be parsed as their continuation.
void TestLayout::appendingToAnOpenBlockAtTheEnd() {
    for (const QString& base : {QStringLiteral("- a\n  - b"), QStringLiteral("> quote"), QStringLiteral("```\ncode"),
                                QStringLiteral("para")}) {
        view_->setPlainText(base);
        QApplication::processEvents();
        for (const QString& appended : {QStringLiteral("\n  - c"), QStringLiteral("\n> more"), QStringLiteral("\nnext"),
                                        QStringLiteral("\n```")}) {
            QTextCursor c(doc_);
            c.movePosition(QTextCursor::End);
            c.insertText(appended);
            QString why;
            QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0,
                     qPrintable(base + QStringLiteral(" + ") + appended + QStringLiteral(": ") + why));
        }
    }
}

// Regression: a programmatic edit can split a surrogate pair. The parser sees U+FFFD there (the
// same length); the cache must still recognize the line.
void TestLayout::editInsideASurrogatePair() {
    view_->setPlainText(QStringLiteral("emoji \U0001F389 here\n\nnext"));
    QTextCursor c(doc_);
    c.setPosition(7);  // between the two halves of 🎉
    c.insertText(QStringLiteral("x"));
    paintNow(*view_);
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
    QCOMPARE(view_->mdLayout()->lineInfo(0)->roles.size(), doc_->firstBlock().text().size());
}

void TestLayout::themesChangeColoursSpacingAndWidth() {
    view_->resize(1400, 1000);
    QApplication::processEvents();
    plumamd::MdLayout* layout = view_->mdLayout();
    const QTextBlock paragraph = doc_->findBlockByNumber(2);
    view_->setTheme(plumacode::Theme::builtin(false));
    paintNow(*view_);
    const QRectF lightRect = layout->blockBoundingRect(paragraph);

    auto custom = plumacode::Theme::fromJsonc(R"({"dark": true, "markdown": {"maxWidth": 500, "lineHeight": 2.0}})");
    QVERIFY(custom);
    view_->setTheme(*custom);
    paintNow(*view_);
    QCOMPARE(layout->theme().markdown.maxWidth, 500.0);
    QCOMPARE(layout->blockBoundingRect(paragraph).width(), 500.0);
    QVERIFY(layout->blockBoundingRect(paragraph).height() > lightRect.height());  // more line spacing
    QCOMPARE(view_->palette().color(QPalette::Base), QColor::fromRgb(QRgb(custom->markdown.colors.background)));
    QCOMPARE(view_->text(), original_);  // a theme never touches the text
    QString why;
    QVERIFY2(layout->verifyConsistency(&why) == 0, qPrintable(why));
}

// E-09: #RRGGBB codes on their colour, in text, in code and in table cells; not in what is
// hidden (a link's address while the caret is elsewhere).
void TestLayout::colourCodesOnTheirColour() {
    view_->setPlainText(QStringLiteral("Orange #FF8800 and `#336699`.\n\n"
                                       "[a link](https://example.com/#123456)\n\n"
                                       "| Colour |\n| --- |\n| #000080 |\n\nEnd"));
    QTextCursor c(doc_);
    c.movePosition(QTextCursor::End);
    view_->setTextCursor(c);
    paintNow(*view_);
    auto colourAt = [&](int blockNumber, const QString& code) -> QColor {
        const QTextBlock b = doc_->findBlockByNumber(blockNumber);
        const int at = int(b.text().indexOf(code));
        if (at < 0) return {};
        QColor last;  // the last range wins where they overlap
        for (const QTextLayout::FormatRange& r : b.layout()->formats())
            if (r.start == at && r.length == 7 && r.format.background().style() != Qt::NoBrush) last = r.format.background().color();
        return last;
    };
    QCOMPARE(colourAt(0, QStringLiteral("#FF8800")), QColor(0xFF, 0x88, 0x00));
    QCOMPARE(colourAt(0, QStringLiteral("#336699")), QColor(0x33, 0x66, 0x99));
    QVERIFY(!colourAt(2, QStringLiteral("#123456")).isValid());
    QCOMPARE(colourAt(6, QStringLiteral("#000080")), QColor(0x00, 0x00, 0x80));
    // The text on it reads: white on navy.
    const QTextBlock row = doc_->findBlockByNumber(6);
    bool white = false;
    for (const QTextLayout::FormatRange& r : row.layout()->formats())
        if (r.start == row.text().indexOf(u'#') && r.format.background().style() != Qt::NoBrush)
            white = r.format.foreground().color() == QColor(Qt::white);
    QVERIFY(white);
    QString why;
    QVERIFY2(view_->mdLayout()->verifyConsistency(&why) == 0, qPrintable(why));
}

QTEST_MAIN(TestLayout)
#include "tst_layout.moc"
