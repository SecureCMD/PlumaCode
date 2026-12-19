// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// JS-01: a JSON file of hundreds of MB keeps its colours and stays editable. Jumping to any
// place of it paints at once (only what is shown is coloured), with the colours and fold
// levels Lexilla's JSON lexer gives when it reads the whole file; the fold levels of the rest
// are set in the background, without blocking.
//
// PLUMACODE_LARGE_MB changes the size of the large file (default 100); PLUMAMD_BENCH_FACTOR
// scales the limits, as for the other benchmarks.

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>

#include <ILexer.h>
#include <Lexilla.h>
#include <SciLexer.h>
#include <Scintilla.h>
#include <ScintillaEditBase.h>

#include <algorithm>
#include <vector>

#ifndef Q_OS_WIN
#include <sys/resource.h>
#endif

#include "BenchFactor.h"
#include "core/LanguageRegistry.h"
#include "editor/EditorView.h"
#include "editor/LargeTextView.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/StatusBar.h"

namespace {

// The text from `from` to `to`, copied: text() makes Scintilla's whole buffer contiguous, which
// can move all of it (a stall the folding did not cause).
QByteArray textRange(EditorView* editor, sptr_t from, sptr_t to) {
    QByteArray out(to - from + 1, '\0');
    Sci_TextRangeFull range{{from, to}, out.data()};
    editor->send(SCI_GETTEXTRANGEFULL, 0, reinterpret_cast<sptr_t>(&range));
    out.chop(1);
    return out;
}

// The most memory the process has had, in MB.
qint64 peakMb() {
#ifdef Q_OS_WIN
    return 0;  // not measured there
#else
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
#ifdef Q_OS_MACOS
    return usage.ru_maxrss >> 20;  // bytes
#else
    return usage.ru_maxrss >> 10;  // KB
#endif
#endif
}

qint64 sizeMb() {
    const qint64 mb = qEnvironmentVariable("PLUMACODE_LARGE_MB").toLongLong();
    return mb > 0 ? mb : 100;
}

class Window : public MainWindow {
public:
    HugeFileAnswer hugeAnswer = HugeFileAnswer::Open;
    int hugeAsked = 0;
    qint64 hugeNeeded = 0;

protected:
    Answer askToSave(DocumentTab*) override { return Answer::Discard; }
    HugeFileAnswer askToOpenHuge(const QString&, qint64, qint64 needed, qint64) override {
        ++hugeAsked;
        hugeNeeded = needed;
        return hugeAnswer;
    }
};

// Longest gap between ticks of a fast timer while it runs.
class StallProbe {
public:
    StallProbe() {
        timer_.setInterval(2);
        QObject::connect(&timer_, &QTimer::timeout, [this] { worst_ = std::max(worst_, clock_.restart()); });
        clock_.start();
        timer_.start();
    }
    qint64 worst() const { return std::max(worst_, clock_.elapsed()); }

private:
    QTimer timer_;
    QElapsedTimer clock_;
    qint64 worst_ = 0;
};

// A record of the large file: 7 lines, at a depth of 1 inside the array.
QByteArray record(qint64 i) {
    return "  {\n    \"id\": " + QByteArray::number(i) +
           ",\n    \"name\": \"\\u00f1and\\u00fa\",\n    \"ok\": true,\n    \"tags\": [1, 2.5, null, \"x\"]\n  },\n";
}

// A record with what a lexer can get wrong: brackets and quotes in strings, escapes, links,
// several levels on one line, empty objects, numbers of every form, blank lines.
QByteArray trickyRecord(int i) {
    return "  {\n    \"name\": \"a {b} [c] \\\"d\\\" \\\\\", \"n\": -" + QByteArray::number(i) +
           ".5e-3,\n    \"url\": \"https://example.com/{x}\",\n    \"deep\": {\"a\": [{\"b\": [1, {\"c\": {}}]}], \"e\": []},\n\n"
           "    \"list\": [\n      [], {},\n      [true, false, null]\n    ],\n    \"u\": \"\\u00e9\\n\\t]\"\n  }" +
           (i % 2 ? ",\n" : ",\n\n");
}

void open(Window& window, const QString& path) {
    window.openFile(path);
    DocumentTab* tab = window.currentDocument();
    while (tab->isLoading()) QTest::qWait(5);
    QTest::qWait(50);
}

// Paints with the line of `position` at the top of the view; how long it took.
qint64 showAt(EditorView* editor, qint64 position) {
    QElapsedTimer clock;
    clock.start();
    editor->send(SCI_SETFIRSTVISIBLELINE, editor->send(SCI_LINEFROMPOSITION, position));
    editor->viewport()->repaint();
    return clock.elapsed();
}

// The lines on screen.
std::pair<sptr_t, sptr_t> shownLines(EditorView* editor) {
    const sptr_t first = editor->send(SCI_GETFIRSTVISIBLELINE);
    return {first, std::min(editor->send(SCI_GETLINECOUNT) - 1, first + editor->send(SCI_LINESONSCREEN))};
}

// Lexilla's JSON lexer, reading the whole of `text` as PlumaCode configures it.
struct Reference {
    ScintillaEditBase view;
    explicit Reference(const QByteArray& text) {
        view.send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(CreateLexer("json")));
        view.send(SCI_SETKEYWORDS, 0, reinterpret_cast<sptr_t>(LanguageRegistry::forName(QStringLiteral("json")).keywords));
        view.send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>("fold"), reinterpret_cast<sptr_t>("1"));
        view.send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>("fold.compact"), reinterpret_cast<sptr_t>("0"));
        view.send(SCI_APPENDTEXT, uptr_t(text.size()), reinterpret_cast<sptr_t>(text.constData()));
        view.send(SCI_COLOURISE, 0, -1);
    }
};

// The styles of lines `first` to `last` are those of the reference.
bool sameStyles(EditorView* editor, Reference& reference, sptr_t first, sptr_t last) {
    for (sptr_t line = first; line <= last; ++line) {
        const sptr_t from = editor->send(SCI_POSITIONFROMLINE, line);
        const sptr_t to = editor->send(SCI_GETLINEENDPOSITION, line);
        for (sptr_t p = from; p < to; ++p) {
            if (editor->send(SCI_GETSTYLEAT, p) != reference.view.send(SCI_GETSTYLEAT, p)) {
                qWarning("line %ld, column %ld: style %ld, Lexilla %ld", long(line), long(p - from),
                         long(editor->send(SCI_GETSTYLEAT, p)), long(reference.view.send(SCI_GETSTYLEAT, p)));
                return false;
            }
        }
    }
    return true;
}

bool sameLevels(EditorView* editor, Reference& reference) {
    const sptr_t lines = editor->send(SCI_GETLINECOUNT);
    for (sptr_t line = 0; line < lines; ++line) {
        if (editor->send(SCI_GETFOLDLEVEL, line) != reference.view.send(SCI_GETFOLDLEVEL, line)) {
            qWarning("line %ld: level %lx, Lexilla %lx", long(line), long(editor->send(SCI_GETFOLDLEVEL, line)),
                     long(reference.view.send(SCI_GETFOLDLEVEL, line)));
            return false;
        }
    }
    return true;
}

// Until the fold levels of every line are set (the last line's), at most `ms`.
bool waitForFolding(EditorView* editor, int ms) {
    const sptr_t last = editor->send(SCI_GETLINECOUNT) - 2;  // "]"
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        if ((editor->send(SCI_GETFOLDLEVEL, last) & SC_FOLDLEVELNUMBERMASK) == SC_FOLDLEVELBASE + 1 &&
            (editor->send(SCI_GETFOLDLEVEL, 1) & SC_FOLDLEVELHEADERFLAG))
            return true;
        QTest::qWait(5);
    }
    return false;
}

}  // namespace

class TestHugeJson : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void sameAsLexilla();
    void large();
    void minified();
    void formatOffered();
    void minifyToLargeView();
    void undoAcrossViewsAfterRestart();
    void tooLargeForMemory();
    void viewSwitch();

private:
    QTemporaryDir dir_;
};

void TestHugeJson::initTestCase() {
    QVERIFY(dir_.isValid());
}

// Coloured a piece at a time, wherever it is shown, and edited: as Lexilla colours and folds
// the whole file.
void TestHugeJson::sameAsLexilla() {
    QByteArray text = "[\n";
    for (int i = 0; text.size() < 3 * 1024 * 1024; ++i) text += trickyRecord(i);
    text += "  {}\n]\n";
    const QString path = dir_.filePath(QStringLiteral("tricky.json"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }
    Window window;
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    open(window, path);
    EditorView* editor = window.currentDocument()->editor();
    QCOMPARE(editor->language().lexer, "json");

    Reference reference(text);
    for (const double at : {0.97, 0.5, 0.25, 0.75, 0.0, 0.5005}) {
        showAt(editor, qint64(double(text.size()) * at));
        const auto [first, last] = shownLines(editor);
        QVERIFY2(sameStyles(editor, reference, first, last), qPrintable(QStringLiteral("shown at %1").arg(at)));
    }
    QVERIFY(waitForFolding(editor, 10000));
    QVERIFY(sameLevels(editor, reference));

    // E-31: the brackets' pair colours come from the scan (not from styles, which only the
    // lines shown have): those of a string have none; each record's opens at the same depth.
    showAt(editor, text.size() / 2);
    QTest::qWait(50);
    {
        constexpr int kBracketIndicator = INDICATOR_CONTAINER + 4;  // EditorView's
        const auto [first, last] = shownLines(editor);
        int records = 0;
        sptr_t recordColour = -1;
        for (sptr_t line = first; line <= last; ++line) {
            const sptr_t start = editor->send(SCI_POSITIONFROMLINE, line);
            const QByteArrayView lineText = editor->text().sliced(start, editor->send(SCI_GETLINEENDPOSITION, line) - start);
            if (lineText == "  {") {
                const sptr_t colour = editor->send(SCI_INDICATORVALUEAT, kBracketIndicator, start + 2);
                QVERIFY(colour != 0);
                if (recordColour < 0) recordColour = colour;
                QCOMPARE(colour, recordColour);
                ++records;
            }
            if (const qsizetype inString = lineText.indexOf("a {b}"); inString >= 0) {
                QCOMPARE(editor->send(SCI_INDICATORVALUEAT, kBracketIndicator, start + inString + 2), sptr_t(0));
                const qsizetype deep = lineText.indexOf("\"deep\": {");
                if (deep >= 0) {
                    const sptr_t colour = editor->send(SCI_INDICATORVALUEAT, kBracketIndicator, start + deep + 8);
                    QVERIFY(colour != 0 && colour != recordColour);
                }
            }
        }
        QVERIFY(records > 0);
    }

    // An object opened near the start, seen from the end: everything after it one level deeper.
    showAt(editor, text.size() - 2000);
    const QByteArray inserted = "  {\"open\": [\n";
    editor->send(SCI_INSERTTEXT, 2, reinterpret_cast<sptr_t>(inserted.constData()));
    text.insert(2, inserted);
    Reference edited(text);
    showAt(editor, text.size() - 2000);
    {
        const auto [first, last] = shownLines(editor);
        QVERIFY(sameStyles(editor, edited, first, last));
    }
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 10000 && editor->send(SCI_GETFOLDLEVEL, editor->send(SCI_GETLINECOUNT) - 2) !=
                                          edited.view.send(SCI_GETFOLDLEVEL, editor->send(SCI_GETLINECOUNT) - 2))
        QTest::qWait(5);
    QTest::qWait(50);
    QVERIFY(sameLevels(editor, edited));
    showAt(editor, 0);
    {
        const auto [first, last] = shownLines(editor);
        QVERIFY(sameStyles(editor, edited, first, last));
    }

    // Folding a block whose end is not set yet waits for it.
    editor->send(SCI_INSERTTEXT, 0, reinterpret_cast<sptr_t>(" "));
    editor->send(SCI_GOTOLINE, 1);
    editor->fold();
    QVERIFY(!editor->send(SCI_GETLINEVISIBLE, 3));
    QVERIFY(!editor->send(SCI_GETLINEVISIBLE, editor->send(SCI_GETLINECOUNT) - 3));
}

void TestHugeJson::large() {
    const QString path = dir_.filePath(QStringLiteral("large.json"));
    qint64 records = 0;
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[\n");
        QByteArray block;
        const qint64 bytes = sizeMb() << 20;
        for (qint64 written = 0; written < bytes; written += block.size()) {
            block.clear();
            while (block.size() < (1 << 20)) block += record(records++);
            QVERIFY(f.write(block) == block.size());
        }
        f.write("  {}\n]\n");
    }
    Window window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QElapsedTimer openClock;
    openClock.start();
    open(window, path);
    const qint64 opened = openClock.elapsed();
    EditorView* editor = window.currentDocument()->editor();
    const qint64 length = editor->send(SCI_GETLENGTH);
    const double factor = benchFactor();

    qInfo("%lld MB in %lld lines: opened in %lld ms, memory %lld MB", length >> 20, qint64(editor->send(SCI_GETLINECOUNT)),
          opened, peakMb());
    // The end at once, coloured.
    StallProbe probe;
    const qint64 toEnd = showAt(editor, length - 2000);
    const sptr_t name = length - 2000 + textRange(editor, length - 2000, length).indexOf("\"name\"");
    QCOMPARE(editor->send(SCI_GETSTYLEAT, name + 1), sptr_t(SCE_JSON_PROPERTYNAME));
    // The middle, too.
    const qint64 toMiddle = showAt(editor, length / 2);

    // The fold levels of the rest, in the background.
    QElapsedTimer clock;
    clock.start();
    QVERIFY(waitForFolding(editor, int(120000 * factor)));
    const qint64 folding = clock.elapsed();
    const qint64 stall = probe.worst();
    qInfo("%lld MB: to the end %lld ms, to the middle %lld ms; all folded in %lld ms, longest stall %lld ms, memory %lld MB",
          length >> 20, toEnd, toMiddle, folding, stall, peakMb());
    QVERIFY2(toEnd < 100 * factor, "jumping to the end waited for the file to be coloured");
    QVERIFY2(toMiddle < 100 * factor, "jumping to the middle waited for the file to be coloured");
    QVERIFY2(stall < 50 * factor, "folding in the background blocked the interface");

    // Typing at the start and at the end (NF-03).
    for (const qint64 at : {qint64(3), length - 100}) {
        editor->send(SCI_GOTOPOS, at);
        editor->send(SCI_SCROLLCARET);
        QTest::qWait(20);
        std::vector<qint64> keys;
        for (int i = 0; i < 50; ++i) {
            QElapsedTimer k;
            k.start();
            QTest::keyClick(editor, Qt::Key_A);
            editor->viewport()->repaint();
            keys.push_back(k.nsecsElapsed() / 1000);
        }
        std::sort(keys.begin(), keys.end());
        const double p95 = keys[keys.size() * 95 / 100] / 1000.0;
        qInfo("keystroke at %lld: p95 %.2f ms", at, p95);
        QVERIFY2(p95 < 16 * factor, "typing is too slow (NF-03)");
    }
    // Saved (reported).
    QElapsedTimer saveClock;
    saveClock.start();
    QVERIFY(window.save(window.currentDocument()));
    QTRY_VERIFY_WITH_TIMEOUT(!window.currentDocument()->isModified(), 120000);
    qInfo("saved in %lld ms, memory %lld MB", saveClock.elapsed(), peakMb());
}

// JS-02: a minified file, a single line of tens of MB (PLUMACODE_MINIFIED_MB, default 20),
// with the colours Lexilla gives. Scintilla lays the whole line out again at each change, and
// the line is coloured whole (long runs of one style are much slower to lay out): about 30 ms per
// MB here, measured and reported; the large file view is the one for such files (tst_largeview).
void TestHugeJson::minified() {
    // JS-02: the code editor itself with a long line (JS-06 sends it to the large file view).
    struct Restore {
        qint64 was = DocumentTab::jsonLongLine();
        ~Restore() { DocumentTab::setJsonLongLine(was); }
    } restore;
    DocumentTab::setJsonLongLine(qint64(1) << 40);
    qint64 mb = qEnvironmentVariable("PLUMACODE_MINIFIED_MB").toLongLong();
    if (mb <= 0) mb = 20;
    const QString path = dir_.filePath(QStringLiteral("minified.json"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[");
        QByteArray block;
        qint64 i = 0;
        for (qint64 written = 0; written < (mb << 20); written += block.size()) {
            block.clear();
            while (block.size() < (1 << 20))
                block += "{\"id\":" + QByteArray::number(i++) + ",\"name\":\"\\u00f1and\\u00fa {x}\",\"ok\":true,\"tags\":[1,2.5,null,\"x\"]},";
            QVERIFY(f.write(block) == block.size());
        }
        f.write("{}]");
    }
    Window window;
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QElapsedTimer clock;
    clock.start();
    StallProbe probe;
    open(window, path);
    const qint64 opened = clock.elapsed();
    const qint64 openStall = probe.worst();
    EditorView* editor = window.currentDocument()->editor();
    const qint64 length = editor->send(SCI_GETLENGTH);
    QCOMPARE(editor->send(SCI_GETLINECOUNT), sptr_t(1));
    const double factor = benchFactor();
    // What Lexilla gives reading the whole line, to compare with what is coloured near the
    // places shown (before typing there).
    Reference reference(QByteArray(editor->text().data(), editor->text().size()));
    sptr_t typed = 0;  // spaces typed before the place compared, which the reference has not
    auto sameAround = [&](sptr_t at) {
        for (sptr_t p = std::max<sptr_t>(typed, at - 1000); p < std::min<sptr_t>(length, at + 1000); ++p)
            if (editor->send(SCI_GETSTYLEAT, p) != reference.view.send(SCI_GETSTYLEAT, p - typed)) {
                qWarning("at %ld: style %ld, Lexilla %ld", long(p), long(editor->send(SCI_GETSTYLEAT, p)),
                         long(reference.view.send(SCI_GETSTYLEAT, p - typed)));
                return false;
            }
        return true;
    };

    std::vector<std::pair<const char*, double>> keystrokes;
    for (const auto& [where, at] : {std::pair{"start", qint64(1)}, std::pair{"middle", length / 2}, std::pair{"end", length - 2}}) {
        QElapsedTimer jump;
        jump.start();
        editor->send(SCI_GOTOPOS, at);
        editor->send(SCI_SCROLLCARET);
        editor->viewport()->repaint();
        const qint64 jumped = jump.elapsed();
        // Coloured there: a property name, as Lexilla colours it.
        const sptr_t name = at + editor->text().sliced(at).indexOf("\"name\"");
        editor->send(SCI_GOTOPOS, name);
        editor->send(SCI_SCROLLCARET);
        editor->viewport()->repaint();
        QCOMPARE(editor->send(SCI_GETSTYLEAT, name), sptr_t(SCE_JSON_PROPERTYNAME));
        QVERIFY(sameAround(name));
        std::vector<qint64> keys;
        for (int i = 0; i < 10; ++i) {
            QElapsedTimer k;
            k.start();
            QTest::keyClick(editor, Qt::Key_Space);  // still valid JSON
            ++typed;
            editor->viewport()->repaint();
            keys.push_back(k.nsecsElapsed() / 1000);
        }
        std::sort(keys.begin(), keys.end());
        const double p90 = keys[keys.size() * 9 / 10] / 1000.0;
        qInfo("%lld MB on one line, at the %s: jump %lld ms, keystroke p90 %.1f ms", length >> 20, where, jumped, p90);
        keystrokes.emplace_back(where, p90);
    }
    qInfo("opened in %lld ms, longest stall %lld ms", opened, openStall);
    for (const auto& [where, p90] : keystrokes)
        QVERIFY2(p90 < 60 * double(length >> 20) * factor,
                 qPrintable(QStringLiteral("typing at the %1 of a long line is too slow").arg(QLatin1String(where))));
}

// JS-03: a minified file offers to be formatted; formatting runs in the background, read-only
// meanwhile, and one undo takes it back; Cancel leaves it as it was; a broken one is refused.
void TestHugeJson::formatOffered() {
    const QString path = dir_.filePath(QStringLiteral("offer.json"));
    QByteArray json = "[";
    for (int i = 0; json.size() < 3 * 1024 * 1024; ++i)
        json += "{\"id\":" + QByteArray::number(i) + ",\"s\":\"a {b} \\\"c\\\"\",\"n\":[1,2.5,null,{}]},";
    json += "{}]";
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json);
    }
    Window window;
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto undo = [&window] { window.commands().action(QStringLiteral("undo"))->trigger(); };

    // JS-06: a line too long for the code editor opens in the large file view, which says so.
    open(window, path);
    DocumentTab* tab = window.currentDocument();
    EditorView* editor = tab->editor();
    InfoBar* bar = tab->infoBar();
    QVERIFY(tab->isLargeView());
    QVERIFY(bar->isVisible());
    QVERIFY2(bar->text().contains(u"3.0 MB"), qPrintable(bar->text()));
    QVERIFY(bar->actionTexts().contains(QStringLiteral("Format JSON")));
    QVERIFY(bar->actionTexts().contains(QStringLiteral("Open in the Code Editor")));
    QVERIFY(!tab->isModified());

    // Formatted: in the code editor, changed; undo goes back to the large view, as it was.
    QVERIFY(bar->trigger(QStringLiteral("Format JSON")));
    QVERIFY(tab->isReformatting());
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
    QVERIFY(!tab->isLargeView());
    QVERIFY(editor->send(SCI_GETLINECOUNT) > 100000);
    QVERIFY(tab->isModified());
    const QByteArray unit = editor->indentUnit();  // the document's indentation
    const QByteArray start = "[\n" + unit + "{\n" + unit + unit + "\"id\": 0,";
    QCOMPARE(QByteArray(editor->text().data(), start.size()), start);
    undo();
    QVERIFY(tab->isLargeView());
    QVERIFY(!tab->isModified());
    QCOMPARE(tab->largeView()->buffer().bytes(), json);

    // Asked for in the code editor: there, without the notice again.
    tab->reformatJson(false);
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
    undo();
    QVERIFY(tab->isLargeView());
    QVERIFY(!tab->isModified());
    // (LV-02: asked first, the line being too long for the code editor.)
    QTimer::singleShot(0, [] {
        for (QWidget* w : QApplication::topLevelWidgets())
            if (auto* box = qobject_cast<QMessageBox*>(w); box && box->objectName() == QLatin1String("longLineQuestion"))
                box->findChild<QPushButton*>(QStringLiteral("openAnyway"))->click();
    });
    window.commands().action(QStringLiteral("toggle_large_view"))->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isLoading(), 20000);
    QVERIFY(!tab->isLargeView());
    QCOMPARE(editor->send(SCI_GETLINECOUNT), sptr_t(1));
    QVERIFY(!bar->isVisible());
    QVERIFY(!tab->isModified());

    // There, cancelled: as it was, editable.
    tab->reformatJson(false);
    QVERIFY(tab->isReformatting());
    QVERIFY(editor->send(SCI_GETREADONLY));
    tab->cancelReformat();
    QVERIFY(!tab->isReformatting());
    QVERIFY(!editor->send(SCI_GETREADONLY));
    QTest::qWait(300);
    QCOMPARE(editor->send(SCI_GETLINECOUNT), sptr_t(1));
    QVERIFY(!tab->isModified());

    // Formatted and minified back (it stays in the code editor): the file's bytes, in two undo steps.
    tab->reformatJson(false);
    // QA-02: not saved meanwhile (the result replaces the text, maybe while the blocks are written).
    QVERIFY(tab->isReformatting());
    QString busy;
    QCOMPARE(tab->save(tab->path(), &busy), DocumentTab::SaveResult::Busy);
    QVERIFY2(busy.contains(u"formatted"), qPrintable(busy));
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
    QVERIFY(editor->send(SCI_GETLINECOUNT) > 100000);
    tab->reformatJson(true);
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
    QVERIFY(!tab->isLargeView());
    QCOMPARE(QByteArray(editor->text().data(), editor->text().size()), json + "\n");  // and a line end
    editor->send(SCI_UNDO);
    QVERIFY(editor->send(SCI_GETLINECOUNT) > 100000);
    editor->send(SCI_UNDO);
    QCOMPARE(QByteArray(editor->text().data(), editor->text().size()), json);
    QVERIFY(!tab->isModified());

    // Brackets that do not pair: refused, and why.
    editor->send(SCI_SETTEXT, 0, reinterpret_cast<sptr_t>("[1, {\"a\": 2}"));
    tab->reformatJson(false);
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 5000);
    QVERIFY2(bar->isVisible() && bar->text().contains(u"not closed"), qPrintable(bar->text()));
    QCOMPARE(editor->send(SCI_GETLINECOUNT), sptr_t(1));
}

// JS-06: minifying a file in the code editor shows the result in the large file view (one line
// is too long for the code editor); undo goes back to the code editor's text; saved, the file
// has the result.
void TestHugeJson::minifyToLargeView() {
    const QString path = dir_.filePath(QStringLiteral("formatted.json"));
    QByteArray json = "[\n";
    for (int i = 0; json.size() < 2 * 1024 * 1024; ++i) json += record(i);
    json += "  {}\n]\n";
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json);
    }
    Window window;
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    open(window, path);
    DocumentTab* tab = window.currentDocument();
    EditorView* editor = tab->editor();
    QVERIFY(!tab->isLargeView());
    editor->send(SCI_GOTOPOS, 10);

    tab->reformatJson(true);
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
    QVERIFY(tab->isLargeView());
    QVERIFY(tab->isModified());
    QVERIFY(tab->infoBar()->isVisible());
    const QByteArray minified = tab->largeView()->buffer().bytes();
    QVERIFY(minified.size() < json.size());
    QVERIFY(!minified.trimmed().contains('\n'));
    QTRY_VERIFY(tab->largeView()->lineCount().has_value());

    // The session keeps the minified text (it is in memory) and gives it back in the large file
    // view, never in the code editor, where its line would take seconds.
    {
        const QList<MainWindow::SessionTab> session = window.sessionTabs(true);
        QCOMPARE(session.size(), 1);
        QVERIFY(session[0].modified);
        QCOMPARE(session[0].doc.text, minified);
        Window other;
        other.restoreSession(session, 0);
        DocumentTab* restored = other.currentDocument();
        QVERIFY(restored && restored->isLargeView());
        QVERIFY(restored->isModified());
        // Behind it, the code editor's formatted text, which undo goes back to (UH-01).
        QCOMPARE(QByteArray(restored->editor()->text().data(), restored->editor()->text().size()), json);
        QCOMPARE(restored->largeView()->buffer().bytes(), minified);
    }

    // Typed in, then undone twice: the typing, and the minifying.
    QTest::keyClick(tab->largeView(), Qt::Key_X);
    QCOMPARE(tab->largeView()->buffer().bytes(), "x" + minified);
    window.commands().action(QStringLiteral("undo"))->trigger();
    QCOMPARE(tab->largeView()->buffer().bytes(), minified);
    QVERIFY(tab->isLargeView());
    window.commands().action(QStringLiteral("undo"))->trigger();
    QVERIFY(!tab->isLargeView());
    QVERIFY(!tab->isModified());
    QCOMPARE(QByteArray(editor->text().data(), editor->text().size()), json);

    // Again, and saved.
    tab->reformatJson(true);
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
    QVERIFY(tab->isLargeView());
    QString error;
    QCOMPARE(tab->save(path, &error), DocumentTab::SaveResult::Ok);
    QVERIFY(!tab->isModified());
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), minified);
    }
    // Undo after saving: the code editor's text, which the file no longer has.
    window.commands().action(QStringLiteral("undo"))->trigger();
    QVERIFY(!tab->isLargeView());
    QVERIFY(tab->isModified());
}

// UH-01: undo between the two views goes on after the session is restored: from the minified
// text back to the formatted file, and from a text formatted from the large view back to it.
void TestHugeJson::undoAcrossViewsAfterRestart() {
    const QString path = dir_.filePath(QStringLiteral("restart.json"));
    QByteArray json = "[\n";
    for (int i = 0; json.size() < 2 * 1024 * 1024; ++i) json += record(i);
    json += "  {}\n]\n";
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json);
    }
    auto undo = [](MainWindow& w) { w.commands().action(QStringLiteral("undo"))->trigger(); };
    QList<MainWindow::SessionTab> session;
    QByteArray minified;
    {
        Window window;
        open(window, path);
        DocumentTab* tab = window.currentDocument();
        tab->reformatJson(true);
        QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
        QVERIFY(tab->isLargeView());
        minified = tab->largeView()->buffer().bytes();
        session = window.sessionTabs(true);
    }
    // Minified in the large view; undo: the file's formatted text, not modified.
    {
        Window window;
        window.restoreSession(session, 0);
        DocumentTab* tab = window.currentDocument();
        QVERIFY(tab->isLargeView());
        QCOMPARE(tab->largeView()->buffer().bytes(), minified);
        undo(window);
        QVERIFY(!tab->isLargeView());
        QCOMPARE(QByteArray(tab->editor()->text().data(), tab->editor()->text().size()), json);
        QVERIFY(!tab->isModified());
        tab->largeView() ? tab->largeView()->close() : void();
    }
    // As it went for the user: the minified text came back in the large view, was formatted
    // there (to the code editor), and the window closed; undo goes back to the minified text.
    {
        // Only the minified text this time, as a session from before this history kept it.
        session[0].history = {};
        Window window;
        window.restoreSession(session, 0);
        DocumentTab* tab = window.currentDocument();
        QVERIFY(tab->isLargeView());
        tab->reformatJson(false);
        QTRY_VERIFY_WITH_TIMEOUT(!tab->isReformatting(), 20000);
        QVERIFY(!tab->isLargeView());
        QVERIFY(tab->isModified());
        session = window.sessionTabs(true);
    }
    {
        Window window;
        window.restoreSession(session, 0);
        DocumentTab* tab = window.currentDocument();
        QVERIFY(!tab->isLargeView());
        QVERIFY(tab->isModified());
        undo(window);
        QVERIFY(tab->isLargeView());
        QCOMPARE(tab->largeView()->buffer().bytes(), minified);
        QVERIFY(tab->isModified());
        tab->largeView()->close();
    }
}

// JS-04: a text file that would take most of the memory asks first: the hex editor, as text
// anyway, or not at all. (The computer's memory is made small here.)
void TestHugeJson::tooLargeForMemory() {
    const QString path = dir_.filePath(QStringLiteral("memory.json"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[\n");
        QByteArray block;
        for (qint64 i = 0; block.size() < (70 << 20);) block += record(i++);
        f.write(block);
        f.write("  {}\n]\n");
    }
    struct Restore {
        ~Restore() { MainWindow::setPhysicalMemory(0); }
    } restore;
    Window window;
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    MainWindow::setPhysicalMemory(qint64(16) << 30);
    window.hugeAnswer = MainWindow::HugeFileAnswer::Cancel;
    QVERIFY(window.openFile(path));
    QCOMPARE(window.hugeAsked, 0);
    window.closeTab(window.currentDocument());

    MainWindow::setPhysicalMemory(qint64(100) << 20);
    QVERIFY(!window.openFile(path));
    QCOMPARE(window.hugeAsked, 1);
    // Two bytes a character and the lines: more than the file, less than four times it.
    QVERIFY2(window.hugeNeeded > (140 << 20) && window.hugeNeeded < (280 << 20), qPrintable(QString::number(window.hugeNeeded)));
    QVERIFY(!window.currentDocument() || window.currentDocument()->path() != QFileInfo(path).absoluteFilePath());

    window.hugeAnswer = MainWindow::HugeFileAnswer::Hex;
    QVERIFY(window.openFile(path));
    QVERIFY(window.currentDocument()->isHexView());
    QCOMPARE(window.currentDocument()->path(), QFileInfo(path).absoluteFilePath());
    window.closeTab(window.currentDocument());

    window.hugeAnswer = MainWindow::HugeFileAnswer::Open;
    open(window, path);
    QVERIFY(!window.currentDocument()->isHexView());
    QCOMPARE(window.currentDocument()->editor()->language().lexer, "json");
    window.closeTab(window.currentDocument());

    // JS-05: the large file view, from the window: typing, the Edit menu, find, go to line,
    // saving a block at a time, and back to the code editor.
    window.hugeAnswer = MainWindow::HugeFileAnswer::Large;
    QVERIFY(window.openFile(path));
    DocumentTab* tab = window.currentDocument();
    QVERIFY(tab->isLargeView());
    LargeTextView* view = tab->largeView();
    QCOMPARE(tab->language().lexer, "json");
    QVERIFY(!tab->isModified());
    view->setSelection(2, 2);
    QTest::keyClicks(view, "{}, ");
    QVERIFY(tab->isModified());
    QVERIFY(window.windowTitle().contains(QFileInfo(path).fileName()));
    window.commands().action(QStringLiteral("undo"))->trigger();
    QVERIFY(!tab->isModified());
    window.commands().action(QStringLiteral("redo"))->trigger();
    QVERIFY(tab->isModified());
    window.commands().action(QStringLiteral("show_find"))->trigger();
    QVERIFY(QApplication::focusWidget() && QApplication::focusWidget() != view);
    QVERIFY(view->find("\"id\": 1000,"));
    QElapsedTimer clock;
    clock.start();
    while (!view->lineCount() && clock.elapsed() < 30000) QTest::qWait(10);
    QVERIFY(view->goToLine(3));
    QCOMPARE(tab->caretLine(), 3);
    // The session keeps its file and place, never its text (it is not read whole): restored,
    // in the large file view again.
    {
        QVERIFY(tab->isModified());
        const QList<MainWindow::SessionTab> session = window.sessionTabs(true);
        QCOMPARE(session.size(), 1);
        QVERIFY(session[0].doc.large);
        QVERIFY(!session[0].modified);
        QVERIFY(session[0].doc.text.isEmpty());
        QCOMPARE(qint64(session[0].view.caret), view->caret());
        Window other;
        other.restoreSession(session, 0);
        QVERIFY(other.currentDocument() && other.currentDocument()->isLargeView());
        QTRY_COMPARE(other.currentDocument()->largeView()->caret(), view->caret());
        other.currentDocument()->largeView()->close();
    }
    QVERIFY(window.save(tab));
    QVERIFY(!tab->isModified());
    QFile saved(path);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.read(10), QByteArray("[\n{},   {\n"));
    saved.close();
    MainWindow::setPhysicalMemory(qint64(16) << 30);
    window.commands().action(QStringLiteral("toggle_large_view"))->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!tab->isLoading(), 20000);
    QVERIFY(!tab->isLargeView());
    QVERIFY(tab->editor()->text().startsWith("[\n{},   {\n"));
}

// LV-01, LV-02: the status bar's switch between the code editor and the large file view: the
// caret stays; unsaved text goes across and undo comes back; a line too long for the code
// editor is asked about first.
void TestHugeJson::viewSwitch() {
    const QString path = dir_.filePath(QStringLiteral("switch.json"));
    const QByteArray json = "[\n  {\"a\": 1},\n  {\"b\": 2}\n]\n";
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json);
    }
    Window window;
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    open(window, path);
    DocumentTab* tab = window.currentDocument();
    EditorView* editor = tab->editor();
    StatusBar* status = window.statusBarWidget();
    QToolButton* toEditor = status->editorViewButton();
    QToolButton* toLarge = status->largeViewButton();
    QVERIFY(status->viewSwitch()->isVisible());
    QVERIFY(toEditor->isChecked());
    QVERIFY(!toLarge->isChecked());

    // A file not changed: read again in the other view, the caret where it was.
    editor->send(SCI_SETSEL, 4, 9);
    toLarge->click();
    QVERIFY(tab->isLargeView());
    QVERIFY(toLarge->isChecked());
    QVERIFY(!toEditor->isChecked());
    QVERIFY(window.commands().action(QStringLiteral("toggle_large_view"))->isChecked());
    QVERIFY(!tab->isModified());
    // LV-03: the tab says so too.
    QTabWidget* tabs = window.tabs();
    QCOMPARE(tabs->tabText(tabs->indexOf(tab)), QStringLiteral("▤ switch.json"));
    QCOMPARE(tabs->tabBar()->accessibleTabName(tabs->indexOf(tab)), QStringLiteral("switch.json, large file view"));
    QCOMPARE(tab->largeView()->anchor(), 4);
    QCOMPARE(tab->largeView()->caret(), 9);
    QVERIFY(tab->largeView()->hasFocus() || !window.isActiveWindow());
    tab->largeView()->setSelection(12, 12);
    // A click on the half already checked does nothing.
    toLarge->click();
    QVERIFY(tab->isLargeView());
    QVERIFY(toLarge->isChecked());
    toEditor->click();
    QVERIFY(!tab->isLargeView());
    QVERIFY(toEditor->isChecked());
    QVERIFY(!tab->isModified());
    QCOMPARE(tabs->tabText(tabs->indexOf(tab)), QStringLiteral("switch.json"));
    QCOMPARE(editor->send(SCI_GETCURRENTPOS), 12);

    // Unsaved: across with the text, typed in there, back; undo goes back over both.
    editor->send(SCI_GOTOPOS, 0);
    editor->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("E"));
    QVERIFY(tab->isModified());
    window.commands().action(QStringLiteral("toggle_large_view"))->trigger();
    QVERIFY(tab->isLargeView());
    QVERIFY(tab->isModified());
    QCOMPARE(tab->largeView()->buffer().bytes(), "E" + json);
    QCOMPARE(tab->largeView()->caret(), 1);
    QCOMPARE(tabs->tabText(tabs->indexOf(tab)), QStringLiteral("▤ switch.json ●"));
    QTest::keyClick(tab->largeView(), Qt::Key_L);
    QCOMPARE(tab->largeView()->buffer().bytes(), "El" + json);
    toEditor->click();
    QVERIFY(!tab->isLargeView());
    QCOMPARE(QByteArray(editor->text().data(), editor->text().size()), "El" + json);
    QCOMPARE(editor->send(SCI_GETCURRENTPOS), 2);
    window.commands().action(QStringLiteral("undo"))->trigger();
    QCOMPARE(QByteArray(editor->text().data(), editor->text().size()), "E" + json);
    window.commands().action(QStringLiteral("undo"))->trigger();
    QCOMPARE(QByteArray(editor->text().data(), editor->text().size()), json);
    QVERIFY(!tab->isModified());

    // A line too long for the code editor: asked first; Cancel stays, Open goes.
    const qint64 was = DocumentTab::jsonLongLine();
    struct Restore {
        qint64 was;
        ~Restore() { DocumentTab::setJsonLongLine(was); }
    } restore{was};
    DocumentTab::setJsonLongLine(16);
    const QString longPath = dir_.filePath(QStringLiteral("long.json"));
    const QByteArray longJson = "[" + QByteArray(40, '1').replace("11", "1,") + "1]\n";
    {
        QFile f(longPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(longJson);
    }
    open(window, longPath);
    tab = window.currentDocument();
    QVERIFY(tab->isLargeView());  // JS-06
    QVERIFY(status->largeViewButton()->isChecked());
    QVERIFY(tab->longLineForEditor() >= 16);
    auto answer = [](const QString& button) {
        QTimer::singleShot(0, [button] {
            for (QWidget* w : QApplication::topLevelWidgets())
                if (auto* box = qobject_cast<QMessageBox*>(w); box && box->objectName() == QLatin1String("longLineQuestion")) {
                    if (button.isEmpty()) box->button(QMessageBox::Cancel)->click();
                    else box->findChild<QPushButton*>(button)->click();
                }
        });
    };
    answer({});
    status->editorViewButton()->click();
    QVERIFY(tab->isLargeView());
    QVERIFY(status->largeViewButton()->isChecked());
    answer(QStringLiteral("openAnyway"));
    status->editorViewButton()->click();
    QTRY_VERIFY(!tab->isLargeView());
    QTRY_COMPARE(QByteArray(tab->editor()->text().data(), tab->editor()->text().size()), longJson);
    QVERIFY(status->editorViewButton()->isChecked());

    // Not for a hex document.
    QVERIFY(tab->toggleHexMode());
    QVERIFY(!status->viewSwitch()->isVisible());
}

QTEST_MAIN(TestHugeJson)

#include "tst_hugejson.moc"
