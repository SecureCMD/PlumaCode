// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// SYS-01: the file types PlumaCode opens by default, ticked in the System Integration panel;
// MAC-08: the first start's offer, in the window.

#include <QAction>
#include <QDockWidget>
#include <QMimeDatabase>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

#include "app/FileAssociations.h"
#include "app/SettingsStore.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"
#include "ui/SystemIntegrationPanel.h"

namespace {

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

// A system that keeps its defaults in memory. Extensions in the same `shared` set change
// together, as types shared by several extensions do.
class FakeSystem : public fileassoc::System {
public:
    QSet<QString> on;
    QList<QSet<QString>> shared;
    QSet<QString> failing;
    QString why;
    QStringList calls;

    QString unavailable() const override { return why; }
    QHash<QString, bool> defaults(const QStringList& extensions) const override {
        QHash<QString, bool> out;
        for (const QString& e : extensions) out.insert(e, on.contains(e));
        return out;
    }
    bool setDefault(const QString& extension, bool value, QString* error) override {
        calls << (value ? QStringLiteral("+") : QStringLiteral("-")) + extension;
        if (failing.contains(extension)) {
            *error = QStringLiteral("no for .%1").arg(extension);
            return false;
        }
        QSet<QString> all{extension};
        for (const QSet<QString>& s : shared)
            if (s.contains(extension)) all = s;
        for (const QString& e : all) {
            if (value) on.insert(e);
            else on.remove(e);
        }
        return true;
    }
};

}  // namespace

class TestSystemIntegration : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir_.filePath(QStringLiteral("qsettings")));
        SettingsStore::setUserPathForTesting(dir_.filePath(QStringLiteral("config/settings.jsonc")));
    }

    void cleanup() { fileassoc::setSystemForTesting(nullptr); }

    // The extensions offered are those the packages declare, once each.
    void packagesDeclareTheExtensions() {
        const QStringList all = fileassoc::allExtensions();
        QCOMPARE(QSet<QString>(all.begin(), all.end()).size(), all.size());
        const QByteArray plist = readFile(QStringLiteral(PLUMACODE_SOURCE_DIR "/resources/macos/Info.plist.in"));
        const QByteArray windows = readFile(QStringLiteral(PLUMACODE_SOURCE_DIR "/scripts/package-windows.ps1"));
        QVERIFY(!plist.isEmpty() && !windows.isEmpty());
        const qsizetype start = plist.indexOf("CFBundleTypeExtensions");
        const QByteArray extensions = plist.mid(start, plist.indexOf("</array>", start) - start);
        for (const QString& ext : all) {
            QVERIFY2(extensions.contains("<string>" + ext.toUtf8() + "</string>"), qPrintable(QStringLiteral("Info.plist: ") + ext));
            QVERIFY2(QRegularExpression(QStringLiteral("[\" ]\\.%1[ \"]").arg(QRegularExpression::escape(ext)))
                         .match(QString::fromUtf8(windows))
                         .hasMatch(),
                     qPrintable(QStringLiteral("package-windows.ps1: ") + ext));
        }
    }

    // Linux: mimeapps.list, read in its order and written as xdg-mime does.
    void xdgFiles() {
        const QString a = dir_.filePath(QStringLiteral("xdg/a.list"));
        const QString b = dir_.filePath(QStringLiteral("xdg/b.list"));
        QVERIFY(writeFile(a, "[Added Associations]\ntext/markdown=x.desktop;\n\n[Default Applications]\ntext/markdown=gone.desktop;typora.desktop;\n"));
        QVERIFY(writeFile(b, "[Default Applications]\ntext/markdown=plumacode.desktop;\ntext/x-python=idle.desktop\n"));
        auto exists = [](const QString& d) { return d != QLatin1String("gone.desktop"); };
        // The first file that names one that exists.
        QCOMPARE(fileassoc::xdg::defaultFor(QStringLiteral("text/markdown"), {a, b}, exists), QStringLiteral("typora.desktop"));
        QCOMPARE(fileassoc::xdg::defaultFor(QStringLiteral("text/x-python"), {a, b}, exists), QStringLiteral("idle.desktop"));
        QCOMPARE(fileassoc::xdg::defaultFor(QStringLiteral("text/csv"), {a, b}, exists), QString());
        // Written: replaced in place, added to the section, the section made, removed.
        const QByteArray file = "[Default Applications]\ntext/markdown=typora.desktop;\n\n[Added Associations]\ntext/x-c=x.desktop;\n";
        QCOMPARE(fileassoc::xdg::withDefault(file, QStringLiteral("text/markdown"), QStringLiteral("plumacode.desktop")),
                 QByteArray("[Default Applications]\ntext/markdown=plumacode.desktop;\n\n[Added Associations]\ntext/x-c=x.desktop;\n"));
        QCOMPARE(fileassoc::xdg::withDefault(file, QStringLiteral("text/x-c"), QStringLiteral("plumacode.desktop")),
                 QByteArray("[Default Applications]\ntext/markdown=typora.desktop;\ntext/x-c=plumacode.desktop;\n\n[Added Associations]\n"
                            "text/x-c=x.desktop;\n"));
        QCOMPARE(fileassoc::xdg::withDefault("[Added Associations]\nx=y;\n", QStringLiteral("text/x-c"), QStringLiteral("p.desktop")),
                 QByteArray("[Added Associations]\nx=y;\n\n[Default Applications]\ntext/x-c=p.desktop;\n"));
        QCOMPARE(fileassoc::xdg::withDefault({}, QStringLiteral("text/x-c"), QStringLiteral("p.desktop")),
                 QByteArray("[Default Applications]\ntext/x-c=p.desktop;\n"));
        QCOMPARE(fileassoc::xdg::withDefault(file, QStringLiteral("text/markdown"), {}),
                 QByteArray("[Default Applications]\n\n[Added Associations]\ntext/x-c=x.desktop;\n"));
        QCOMPARE(fileassoc::xdg::withDefault(file, QStringLiteral("text/csv"), {}), file);
    }

    // The application before is remembered, to give the extension back.
    void previousHandlers() {
        fileassoc::setPreviousHandler(QStringLiteral("md"), QStringLiteral("typora.desktop"));
        QCOMPARE(fileassoc::previousHandler(QStringLiteral("md")), QStringLiteral("typora.desktop"));
        fileassoc::setPreviousHandler(QStringLiteral("md"), {});
        QCOMPARE(fileassoc::previousHandler(QStringLiteral("md")), QString());
    }

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    // Linux, for real, in folders of its own (XDG_* point at them).
    void xdgSystem() {
        const QString root = dir_.filePath(QStringLiteral("xdg-system"));
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_CONFIG_DIRS", (root + QStringLiteral("/etc")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_DATA_DIRS", (root + QStringLiteral("/usr")).toUtf8());
        fileassoc::System& system = fileassoc::platformSystem();
        QVERIFY(!system.unavailable().isEmpty());  // no plumacode.desktop
        // Markdown's type, as this system knows it (without shared-mime-info, plain text).
        const QMimeType type = QMimeDatabase().mimeTypeForFile(QStringLiteral("file.md"), QMimeDatabase::MatchExtension);
        const QByteArray mime = !type.isValid() || type.isDefault() ? QByteArray("text/plain") : type.name().toUtf8();
        QVERIFY(writeFile(root + QStringLiteral("/data/applications/plumacode.desktop"), "[Desktop Entry]\nName=PlumaCode\n"));
        QVERIFY(writeFile(root + QStringLiteral("/usr/applications/typora.desktop"), "[Desktop Entry]\nName=Typora\n"));
        QVERIFY(writeFile(root + QStringLiteral("/usr/applications/defaults.list"), "[Default Applications]\n" + mime + "=typora.desktop\n"));
        QCOMPARE(system.unavailable(), QString());
        QCOMPARE(system.defaults({QStringLiteral("md")}).value(QStringLiteral("md")), false);
        QString error;
        QVERIFY2(system.setDefault(QStringLiteral("md"), true, &error), qPrintable(error));
        QVERIFY(readFile(root + QStringLiteral("/config/mimeapps.list")).contains(mime + "=plumacode.desktop;"));
        QCOMPARE(system.defaults({QStringLiteral("md"), QStringLiteral("markdown")}),
                 (QHash<QString, bool>{{QStringLiteral("md"), true}, {QStringLiteral("markdown"), true}}));
        // Off: back to Typora, written as the user's choice.
        QVERIFY2(system.setDefault(QStringLiteral("md"), false, &error), qPrintable(error));
        QVERIFY(readFile(root + QStringLiteral("/config/mimeapps.list")).contains(mime + "=typora.desktop;"));
        QCOMPARE(system.defaults({QStringLiteral("md")}).value(QStringLiteral("md")), false);
    }
#endif

    // The panel: a tick per extension, a group's tick for all of it; what the system says.
    void panel() {
        FakeSystem fake;
        fake.on = {QStringLiteral("md"), QStringLiteral("markdown"), QStringLiteral("txt")};
        fake.shared = {{QStringLiteral("yml"), QStringLiteral("yaml")}};
        fake.failing = {QStringLiteral("rs")};
        fileassoc::setSystemForTesting(&fake);
        SystemIntegrationPanel panel;
        auto state = [&panel](const QString& ext) { return panel.item(ext)->checkState(0); };
        QCOMPARE(state(QStringLiteral("md")), Qt::Checked);
        QCOMPARE(state(QStringLiteral("json")), Qt::Unchecked);
        QCOMPARE(panel.item(QStringLiteral("md"))->parent()->checkState(0), Qt::Checked);          // Markdown: all
        QCOMPARE(panel.item(QStringLiteral("txt"))->parent()->checkState(0), Qt::PartiallyChecked);  // Text: some
        QVERIFY(panel.types()->isEnabled());
        // Ticked: made the default; one sharing its type shows it too.
        panel.item(QStringLiteral("yml"))->setCheckState(0, Qt::Checked);
        QCOMPARE(fake.calls, QStringList{QStringLiteral("+yml")});
        QCOMPARE(state(QStringLiteral("yaml")), Qt::Checked);
        // Unticked: given back.
        panel.item(QStringLiteral("md"))->setCheckState(0, Qt::Unchecked);
        QVERIFY(!fake.on.contains(QStringLiteral("md")));
        QCOMPARE(panel.item(QStringLiteral("md"))->parent()->checkState(0), Qt::PartiallyChecked);
        // A whole group, only those not so yet.
        fake.calls.clear();
        panel.item(QStringLiteral("txt"))->parent()->setCheckState(0, Qt::Checked);
        QCOMPARE(fake.calls, (QStringList{QStringLiteral("+text"), QStringLiteral("+log")}));
        QCOMPARE(panel.item(QStringLiteral("txt"))->parent()->checkState(0), Qt::Checked);
        // The system says no: told, and the tick shows what is true.
        panel.item(QStringLiteral("rs"))->setCheckState(0, Qt::Checked);
        QCOMPARE(state(QStringLiteral("rs")), Qt::Unchecked);
        QVERIFY2(panel.message().contains(QStringLiteral("no for .rs")), qPrintable(panel.message()));
        // Changed elsewhere: Check Again reads it.
        fake.on.insert(QStringLiteral("json"));
        panel.refresh();
        QCOMPARE(state(QStringLiteral("json")), Qt::Checked);
        // Not possible here: said, and nothing to tick.
        fake.why = QStringLiteral("not installed");
        panel.refresh();
        QVERIFY(!panel.types()->isEnabled());
    }

    // MAC-08: the first start's offer is a bar in the window, not a window of its own; Set Up
    // opens the panel, inside the window too.
    void offerInTheWindow() {
        FakeSystem fake;
        fileassoc::setSystemForTesting(&fake);
        MainWindow w;
        w.show();
        QVERIFY(w.windowMessage()->isHidden());
        w.offerSystemIntegration();
        InfoBar* bar = w.windowMessage();
        QVERIFY(bar->isVisible());
        QVERIFY(bar->window() == &w);
        QVERIFY(bar->text().contains(QStringLiteral("Finder")));
        QVERIFY(bar->trigger(QStringLiteral("Set Up…")));
        QVERIFY(bar->isHidden());
        QVERIFY(w.systemIntegrationPanel());
        QVERIFY(w.systemIntegrationPanel()->isVisible());
        QVERIFY(!w.systemIntegrationPanel()->isFloating());
        // Closed, and the menu brings it back.
        w.systemIntegrationPanel()->close();
        QAction* action = w.commands().action(QStringLiteral("system_integration"));
        QVERIFY(action);
        action->trigger();
        QVERIFY(w.systemIntegrationPanel()->isVisible());
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestSystemIntegration)
#include "tst_systemintegration.moc"
