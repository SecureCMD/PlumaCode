// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MAC-02, MAC-03: whether the Finder extension is on (from pluginkit), and the view that turns
// it on (in the System Integration panel, SYS-01).

#include <QAction>
#include <QPushButton>
#include <QTest>

#include "app/FinderIntegration.h"
#include "ui/FinderIntegrationView.h"
#include "ui/MainWindow.h"

using finder::State;

class TestFinderIntegration : public QObject {
    Q_OBJECT

private slots:
    void pluginKitOutput() {
        const QString id = QString::fromLatin1(finder::extensionId);
        QCOMPARE(finder::parsePluginKit(QString()), State::NotRegistered);
        QCOMPARE(finder::parsePluginKit(QStringLiteral(" (0 plug-ins)\n")), State::NotRegistered);
        QCOMPARE(finder::parsePluginKit(QStringLiteral("+    %1(0.1.0)\n").arg(id)), State::Enabled);
        QCOMPARE(finder::parsePluginKit(QStringLiteral("-    %1(0.1.0)\n").arg(id)), State::Disabled);
        // No choice yet: off. With -v there are more columns.
        QCOMPARE(finder::parsePluginKit(QStringLiteral("     %1(0.1.0)\tUUID\t2026-11-09\t/Applications/PlumaCode.app\n").arg(id)),
                 State::Disabled);
        // Another extension whose name starts like ours is not ours.
        QCOMPARE(finder::parsePluginKit(QStringLiteral("+    %1Beta(1.0)\n").arg(id)), State::NotRegistered);
        QCOMPARE(finder::parsePluginKit(QStringLiteral("+    com.other.Finder(1.0)\n-    %1(0.1.0)\n").arg(id)),
                 State::Disabled);
    }

    void registeredCopies() {
        const QString id = QString::fromLatin1(finder::extensionId);
        const QString output = QStringLiteral(
            "+    %1(0.1.0)\tF8C3E30F\t2026-11-09 10:48:58 +0000\t/Users/me/src/build/PlumaCode.app/Contents/PlugIns/PlumaCodeFinder.appex\n"
            "     %1(0.1.0)\t89874564\t2026-11-09 10:54:07 +0000\t/Applications/Pluma Code.app/Contents/PlugIns/PlumaCodeFinder.appex\n"
            "+    com.other.Finder(1.0)\tAAAA\t2026-11-09\t/Applications/Other.app/Contents/PlugIns/X.appex\n"
            " (3 plug-ins)\n").arg(id);
        QCOMPARE(finder::registeredPaths(output),
                 QStringList({QStringLiteral("/Users/me/src/build/PlumaCode.app/Contents/PlugIns/PlumaCodeFinder.appex"),
                              QStringLiteral("/Applications/Pluma Code.app/Contents/PlugIns/PlumaCodeFinder.appex")}));
        QVERIFY(finder::registeredPaths(QString()).isEmpty());
    }

    void view() {
        State state = State::Disabled;
        int enabled = 0;
        bool fail = false;
        FinderIntegrationView dialog(
            nullptr, [&state] { return state; },
            [&](QString* error) {
                ++enabled;
                if (fail) {
                    *error = QStringLiteral("pluginkit said no");
                    return false;
                }
                state = State::Enabled;
                return true;
            });
        QVERIFY(dialog.status().contains(QStringLiteral("off")));
        QVERIFY(!dialog.turnOnButton()->isHidden());
        dialog.turnOnButton()->click();
        QCOMPARE(enabled, 1);
        QVERIFY(dialog.status().contains(QStringLiteral("on")));
        QVERIFY(dialog.turnOnButton()->isHidden());
        // pluginkit fails: it says so and points to System Settings.
        state = State::NotRegistered;
        fail = true;
        dialog.refresh();
        QVERIFY(!dialog.turnOnButton()->isHidden());
        dialog.turnOnButton()->click();
        QVERIFY(dialog.status().contains(QStringLiteral("pluginkit said no")));
        QVERIFY(dialog.status().contains(QStringLiteral("System Settings")));
        // A build without the extension.
        state = State::Missing;
        dialog.refresh();
        QVERIFY(dialog.turnOnButton()->isHidden());
        QVERIFY(dialog.settingsButton()->isHidden());
    }

    void command() {
        MainWindow w;
        // SYS-01: Finder is in the System Integration panel, on macOS in the application menu.
        QVERIFY(!w.commands().contains(QStringLiteral("finder_integration")));
        QAction* action = w.commands().action(QStringLiteral("system_integration"));
        QVERIFY(action);
#ifdef Q_OS_MACOS
        QCOMPARE(action->menuRole(), QAction::ApplicationSpecificRole);
#endif
        // Tests are not in an app bundle.
        QVERIFY(finder::extensionPath().isEmpty());
        QCOMPARE(finder::state(), State::Missing);
    }
};

QTEST_MAIN(TestFinderIntegration)
#include "tst_finderintegration.moc"
