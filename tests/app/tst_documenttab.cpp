// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// DocumentTab: files open and save byte for byte in every encoding and line ending (F-03),
// binaries are refused (F-10), and format changes count as modifications.

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <ILoader.h>
#include <Scintilla.h>

#include "editor/EditorView.h"
#include "ui/DocumentTab.h"

using plumacode::Encoding;
using plumacode::LineEnding;

Q_DECLARE_METATYPE(plumacode::Encoding)
Q_DECLARE_METATYPE(plumacode::LineEnding)

namespace {

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

void typeAtEnd(EditorView* editor, const QByteArray& utf8) {
    editor->send(SCI_DOCUMENTEND);
    editor->send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
}

}  // namespace

class TestDocumentTab : public QObject {
    Q_OBJECT

private slots:
    void roundTrip_data();
    void roundTrip();
    void editKeepsTheFileFormat();
    void utf8FileIsLoadedWithoutConversion();
    void mixedLineEndingsAreNormalizedOnSave();
    void changingTheFormatIsAModification();
    void unencodableTextIsRejected();
    void binaryFilesOpenInHex();
    void reopenWithEncoding();
    void pastedLineEndingsBecomeTheBufferFormat();
    void languageFollowsTheFileName();
    void backgroundLoad();
    void backgroundLoadFailureKeepsTheDocument();
    void backgroundLoadCanBeAbandoned();
    void reloadKeepsTheCaretLine();
    void loaderKeepsTheViewIntact();
    void diskState();
    void cleanup() { DocumentTab::setBackgroundLoadThreshold(1024 * 1024); }

private:
    QTemporaryDir dir_;
};

void TestDocumentTab::roundTrip_data() {
    QTest::addColumn<Encoding>("encoding");
    QTest::addColumn<LineEnding>("ending");
    const struct {
        Encoding encoding;
        const char* name;
    } encodings[] = {{Encoding::Utf8, "UTF-8"},
                     {Encoding::Utf8Bom, "UTF-8 BOM"},
                     {Encoding::Utf16LE, "UTF-16 LE"},
                     {Encoding::Utf16BE, "UTF-16 BE"},
                     {Encoding::Latin1, "Latin-1"}};
    const struct {
        LineEnding ending;
        const char* name;
    } endings[] = {{LineEnding::LF, "LF"}, {LineEnding::CRLF, "CRLF"}, {LineEnding::CR, "CR"}};
    for (const auto& e : encodings)
        for (const auto& l : endings)
            QTest::addRow("%s %s", e.name, l.name) << e.encoding << l.ending;
}

// Open and save without touching: the file does not change by a single byte.
void TestDocumentTab::roundTrip() {
    QFETCH(Encoding, encoding);
    QFETCH(LineEnding, ending);
    const bool unicode = encoding != Encoding::Latin1;
    const QString text = unicode ? QStringLiteral("# Título\n\n\tcódigo  \n日本語 🎉\nno final newline")
                                 : QStringLiteral("# Título\n\n\tcódigo  \naño ü ß\nno final newline");
    const QByteArray bytes = plumacode::encodeText(text, {encoding, ending, false}).value();
    const QString in = dir_.filePath(QStringLiteral("in.txt"));
    const QString out = dir_.filePath(QStringLiteral("out.txt"));
    QVERIFY(writeFile(in, bytes));

    DocumentTab tab;
    QCOMPARE(tab.load(in), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.format().encoding, encoding);
    QCOMPARE(tab.format().lineEnding, ending);
    QVERIFY(!tab.isModified());
    QCOMPARE(QString::fromUtf8(tab.editor()->content()), text);  // the buffer is UTF-8 with '\n'
    QCOMPARE(tab.save(out), DocumentTab::SaveResult::Ok);
    QCOMPARE(readFile(out), bytes);
}

void TestDocumentTab::editKeepsTheFileFormat() {
    const QString path = dir_.filePath(QStringLiteral("edit.txt"));
    QVERIFY(writeFile(path, plumacode::encodeText(u"a\nb\n", {Encoding::Utf16BE, LineEnding::CRLF, false}).value()));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    typeAtEnd(tab.editor(), "c\nd");
    QVERIFY(tab.isModified());
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QVERIFY(!tab.isModified());
    QCOMPARE(readFile(path),
             plumacode::encodeText(u"a\nb\nc\nd", {Encoding::Utf16BE, LineEnding::CRLF, false}).value());
}

// The common case (UTF-8, LF) goes straight into the editor, without a decode/encode copy.
void TestDocumentTab::utf8FileIsLoadedWithoutConversion() {
    const QString path = dir_.filePath(QStringLiteral("plain.txt"));
    const QByteArray bytes("caf\xC3\xA9\n\xE2\x80\xA8x\xC2\xA0y\n");  // U+2028 and nbsp survive
    QVERIFY(writeFile(path, bytes));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.editor()->content(), bytes);
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QCOMPARE(readFile(path), bytes);
}

void TestDocumentTab::mixedLineEndingsAreNormalizedOnSave() {
    const QString path = dir_.filePath(QStringLiteral("mixed.txt"));
    QVERIFY(writeFile(path, "a\r\nb\r\nc\nd\r\n"));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QVERIFY(tab.format().mixedLineEndings);
    QCOMPARE(tab.format().lineEnding, LineEnding::CRLF);
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QVERIFY(!tab.format().mixedLineEndings);
    QCOMPARE(readFile(path), QByteArray("a\r\nb\r\nc\r\nd\r\n"));
}

void TestDocumentTab::changingTheFormatIsAModification() {
    const QString path = dir_.filePath(QStringLiteral("format.txt"));
    QVERIFY(writeFile(path, "x\ny\n"));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QSignalSpy modified(&tab, &DocumentTab::modifiedChanged);

    tab.setLineEnding(LineEnding::CRLF);
    QVERIFY(tab.isModified());
    QVERIFY(modified.count() > 0);
    tab.setEncoding(Encoding::Utf16LE);
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QVERIFY(!tab.isModified());
    QCOMPARE(readFile(path), QByteArray("\xFF\xFEx\0\r\0\n\0y\0\r\0\n\0", 14));

    // Setting the same value again changes nothing.
    tab.setEncoding(Encoding::Utf16LE);
    tab.setLineEnding(LineEnding::CRLF);
    QVERIFY(!tab.isModified());
}

void TestDocumentTab::unencodableTextIsRejected() {
    const QString path = dir_.filePath(QStringLiteral("latin.txt"));
    const QByteArray original("caf\xE9\n");
    QVERIFY(writeFile(path, original));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.format().encoding, Encoding::Latin1);
    QVERIFY(tab.canEncode());
    typeAtEnd(tab.editor(), "日本");
    QVERIFY(!tab.canEncode());
    QString error;
    QCOMPARE(tab.save(path, &error), DocumentTab::SaveResult::Unencodable);
    QVERIFY(error.contains(QLatin1String("Latin-1")));
    QCOMPARE(readFile(path), original);  // untouched
    QVERIFY(tab.isModified());
}

// HX-02: a binary file opens in the hex editor; asked for as text, it is kept verbatim (F-10).
void TestDocumentTab::binaryFilesOpenInHex() {
    const QString path = dir_.filePath(QStringLiteral("image.png"));
    const QByteArray png("\x89PNG\r\n\x1A\n\0\0\0\rIHDR", 16);
    QVERIFY(writeFile(path, png));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QVERIFY(tab.isHexView());
    QVERIFY(!tab.isModified());
    QCOMPARE(tab.content(), png);
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QCOMPARE(readFile(path), png);
    QCOMPARE(tab.load(path, nullptr, true), DocumentTab::LoadResult::Ok);
    QVERIFY(!tab.isHexView());
    QCOMPARE(tab.format().encoding, Encoding::Latin1);
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);  // even this round-trips
    QCOMPARE(readFile(path), png);
    // Valid UTF-8 with NULs and mixed line endings is kept verbatim too.
    const QByteArray mixed("a\0\r\nb\rc\n\xC3\xB1", 11);
    QVERIFY(writeFile(path, mixed));
    QCOMPARE(tab.load(path, nullptr, true), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QCOMPARE(readFile(path), mixed);
}

void TestDocumentTab::reopenWithEncoding() {
    const QString path = dir_.filePath(QStringLiteral("reopen.txt"));
    const QByteArray bytes("a\xC3\xB1o\n");
    QVERIFY(writeFile(path, bytes));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.format().encoding, Encoding::Utf8);

    QCOMPARE(tab.load(path, nullptr, false, Encoding::Latin1), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.format().encoding, Encoding::Latin1);
    QCOMPARE(QString::fromUtf8(tab.editor()->content()), QStringLiteral("aÃ±o\n"));
    QVERIFY(!tab.isModified());
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QCOMPARE(readFile(path), bytes);

    QVERIFY(writeFile(path, "a\xF1o\n"));
    QString error;
    QCOMPARE(tab.load(path, &error, false, Encoding::Utf8), DocumentTab::LoadResult::InvalidEncoding);
    QVERIFY(!error.isEmpty());
    QCOMPARE(tab.format().encoding, Encoding::Latin1);  // the document is left as it was
}

// Text pasted with Windows line endings uses '\n' in the buffer, so the file's own style applies.
void TestDocumentTab::pastedLineEndingsBecomeTheBufferFormat() {
    const QString saved = QGuiApplication::clipboard()->text();  // the test uses the real clipboard
    auto restore = qScopeGuard([&] { QGuiApplication::clipboard()->setText(saved); });
    DocumentTab tab;
    tab.startNew();
    tab.editor()->send(SCI_COPYTEXT, 6, reinterpret_cast<sptr_t>("a\r\nb\r\n"));
    tab.editor()->send(SCI_PASTE);
    QCOMPARE(tab.editor()->content(), QByteArray("a\nb\n"));
}

void TestDocumentTab::languageFollowsTheFileName() {
    DocumentTab tab;
    tab.startNew();
    QCOMPARE(tab.language().name, QStringLiteral("Plain Text"));
    // Saving an untitled plain-text document as script.py makes it Python.
    QCOMPARE(tab.save(dir_.filePath(QStringLiteral("script.py"))), DocumentTab::SaveResult::Ok);
    QCOMPARE(tab.language().name, QStringLiteral("Python"));
    // A language chosen by hand is kept by Save As.
    tab.setLanguage(LanguageRegistry::forName(QStringLiteral("rust")));
    QCOMPARE(tab.save(dir_.filePath(QStringLiteral("other.py"))), DocumentTab::SaveResult::Ok);
    QCOMPARE(tab.language().name, QStringLiteral("Rust"));
}


namespace {

QByteArray numberedLines(int count, const char* ending = "\n") {
    QByteArray out;
    for (int i = 0; i < count; ++i) out += "line " + QByteArray::number(i) + " ñ" + ending;
    return out;
}

}  // namespace

void TestDocumentTab::backgroundLoad() {
    DocumentTab::setBackgroundLoadThreshold(1024);
    const QString path = dir_.filePath(QStringLiteral("big.txt"));
    const QByteArray bytes = numberedLines(20000, "\r\n");
    QVERIFY(writeFile(path, bytes));

    DocumentTab tab;
    tab.startNew();
    QSignalSpy finished(&tab, &DocumentTab::loadFinished);
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Loading);
    QVERIFY(tab.isLoading());
    QVERIFY(!tab.isPristine());  // opening another file must not take this tab
    QCOMPARE(tab.loadingPath(), QFileInfo(path).absoluteFilePath());
    QCOMPARE(tab.fileName(), QStringLiteral("big.txt"));
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Busy);
    QVERIFY(tab.editor()->send(SCI_GETREADONLY));  // typing now would be lost

    QVERIFY(finished.wait(10000));
    QCOMPARE(finished.first().at(0).toBool(), true);
    QVERIFY(!tab.isLoading());
    QVERIFY(!tab.isModified());
    QVERIFY(!tab.editor()->send(SCI_GETREADONLY));
    QCOMPARE(tab.path(), QFileInfo(path).absoluteFilePath());
    QCOMPARE(tab.format().lineEnding, LineEnding::CRLF);
    QCOMPARE(tab.editor()->content(), numberedLines(20000));
    // The loaded document is a normal one: undo works and the save point is set.
    typeAtEnd(tab.editor(), "x");
    QVERIFY(tab.isModified());
    tab.editor()->send(SCI_UNDO);
    QVERIFY(!tab.isModified());
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);
    QCOMPARE(readFile(path), bytes);
}

void TestDocumentTab::backgroundLoadFailureKeepsTheDocument() {
    DocumentTab::setBackgroundLoadThreshold(1024);
    const QString path = dir_.filePath(QStringLiteral("latin-big.txt"));
    QVERIFY(writeFile(path, numberedLines(1000).replace("ñ", "\xF1")));  // Latin-1
    DocumentTab tab;
    QSignalSpy finished(&tab, &DocumentTab::loadFinished);
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Loading);
    QVERIFY(finished.wait(10000));
    QCOMPARE(tab.format().encoding, Encoding::Latin1);
    const QByteArray before = tab.editor()->content();

    // Reopening as UTF-8 fails late, on the worker: the document stays as it was.
    QCOMPARE(tab.load(path, nullptr, false, Encoding::Utf8), DocumentTab::LoadResult::Loading);
    QVERIFY(finished.wait(10000));
    QCOMPARE(finished.last().at(0).toBool(), false);
    QVERIFY(finished.last().at(1).toString().contains(QLatin1String("UTF-8")));
    QCOMPARE(tab.editor()->content(), before);
    QCOMPARE(tab.format().encoding, Encoding::Latin1);
    QVERIFY(!tab.editor()->send(SCI_GETREADONLY));
}

// Closing a tab or opening something else while a large file loads stops the worker.
void TestDocumentTab::backgroundLoadCanBeAbandoned() {
    DocumentTab::setBackgroundLoadThreshold(1024);
    const QString path = dir_.filePath(QStringLiteral("abandon.txt"));
    QVERIFY(writeFile(path, numberedLines(400000)));
    for (int i = 0; i < 20; ++i) {
        auto* tab = new DocumentTab;
        QCOMPARE(tab->load(path), DocumentTab::LoadResult::Loading);
        if (i % 3 == 1) QTest::qWait(i);
        if (i % 2 == 0) {
            delete tab;  // waits for the worker, which then reports to nobody
        } else {
            QSignalSpy finished(tab, &DocumentTab::loadFinished);
            tab->startNew();
            QVERIFY(!tab->isLoading());
            QTest::qWait(20);
            QCOMPARE(finished.count(), 0);  // the abandoned load never lands
            QVERIFY(tab->isPristine());
            delete tab;
        }
    }
    QCoreApplication::processEvents();  // results posted for deleted tabs are dropped
}

void TestDocumentTab::reloadKeepsTheCaretLine() {
    const QString path = dir_.filePath(QStringLiteral("reload.txt"));
    QVERIFY(writeFile(path, numberedLines(300)));
    DocumentTab tab;
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    tab.editor()->send(SCI_GOTOLINE, 150);
    QVERIFY(writeFile(path, "new first line\n" + numberedLines(300)));
    QCOMPARE(tab.reload(), DocumentTab::LoadResult::Ok);
    QVERIFY(tab.editor()->content().startsWith("new first line\n"));
    QCOMPARE(tab.editor()->caretLine(), 151);  // 1-based
}

// Regression: SCI_CREATELOADER resets the view's line visibility; only line 0 stayed visible.
void TestDocumentTab::loaderKeepsTheViewIntact() {
    DocumentTab tab;
    tab.startNew();
    tab.editor()->setContent("a\nb\nc\nd\n");
    tab.editor()->send(SCI_GOTOPOS, 4);
    Scintilla::ILoader* loader = tab.editor()->createLoader(10);
    QCOMPARE(tab.editor()->send(SCI_VISIBLEFROMDOCLINE, 3), sptr_t(3));
    QCOMPARE(tab.editor()->send(SCI_GETCURRENTPOS), sptr_t(4));
    loader->Release();
}

void TestDocumentTab::diskState() {
    const QString path = dir_.filePath(QStringLiteral("disk.txt"));
    QVERIFY(writeFile(path, "one\n"));
    DocumentTab tab;
    QCOMPARE(tab.checkDisk(), DocumentTab::DiskState::Unchanged);  // untitled
    QCOMPARE(tab.load(path), DocumentTab::LoadResult::Ok);
    QCOMPARE(tab.checkDisk(), DocumentTab::DiskState::Unchanged);
    QVERIFY(writeFile(path, "one two\n"));
    QCOMPARE(tab.checkDisk(), DocumentTab::DiskState::Changed);
    tab.acknowledgeDisk();
    QCOMPARE(tab.checkDisk(), DocumentTab::DiskState::Unchanged);
    QVERIFY(QFile::remove(path));
    QCOMPARE(tab.checkDisk(), DocumentTab::DiskState::Deleted);
    tab.setMissingOnDisk(true);
    QVERIFY(tab.isModified());
    QCOMPARE(tab.save(path), DocumentTab::SaveResult::Ok);  // saving brings it back
    QVERIFY(!tab.isModified());
    QVERIFY(!tab.isMissingOnDisk());
    QCOMPARE(tab.checkDisk(), DocumentTab::DiskState::Unchanged);  // our own save is no change
}

QTEST_MAIN(TestDocumentTab)
#include "tst_documenttab.moc"
