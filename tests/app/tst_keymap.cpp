// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// Commands and key bindings (phase 3, block 2): Sublime's default keys (U-08), the user's
// keybindings.jsonc applied while the editor runs (C-02), and the command registry (B-04).

#include <QAction>
#include <QDir>
#include <QFile>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTest>

#include <Scintilla.h>

#include "app/Keymap.h"
#include "app/SettingsStore.h"
#include "remote/Wsl.h"
#include "editor/EditorView.h"
#include "ui/DocumentTab.h"
#include "ui/InfoBar.h"
#include "ui/MainWindow.h"

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QKeySequence keys(const char* text) {
    return QKeySequence::fromString(QString::fromLatin1(text), QKeySequence::PortableText);
}

std::optional<QList<Keymap::Binding>> parse(const QByteArray& jsonc, QStringList* problems,
                                            const QString& platform = Keymap::currentPlatform()) {
    return Keymap::parse(jsonc, problems, platform);
}

}  // namespace

class TestKeymap : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { plumacode::remote::wsl::setAvailableForTesting(true); }  // the WSL commands too

    void init() {
        QVERIFY(dir_.isValid());
        path_ = dir_.filePath(QStringLiteral("config/settings.jsonc"));
        QFile::remove(path_);
        QFile::remove(dir_.filePath(QStringLiteral("config/keybindings.jsonc")));
        SettingsStore::setUserPathForTesting(path_);
        QDir().mkpath(QFileInfo(path_).absolutePath());  // as after Settings… once: watched
    }

    // The defaults of every system parse without problems, with no keys bound twice, and every
    // command in them exists.
    void defaultsAreValid() {
        MainWindow w;
        for (const QString& platform : {QStringLiteral("macos"), QStringLiteral("windows"), QStringLiteral("linux")}) {
            QStringList problems;
            const auto bindings = parse(Keymap::defaultsJsonc(), &problems, platform);
            QVERIFY(bindings);
            QVERIFY2(problems.isEmpty(), qPrintable(problems.join(u'\n')));
            QSet<QKeySequence> seen;
            for (const Keymap::Binding& b : *bindings) {
#ifndef PLUMACODE_TERMINAL
                // TM-01: no terminal on this system yet, its keys there for the others.
                if (b.command.endsWith(QLatin1String("_terminal"))) continue;
#endif
                QVERIFY2(w.commands().contains(b.command), qPrintable(platform + u' ' + b.command));
                QVERIFY2(!seen.contains(b.keys), qPrintable(platform + u' ' + b.keys.toString()));
                seen.insert(b.keys);
            }
        }
        // Every command has keys, except those without keys in Sublime either (and Connect to
        // Server and its commands, and remote images, which Sublime does not have, like Open
        // Folder; and the layouts and splits VS Code has no keys for either); on Windows Quit
        // (Alt+F4 is the system's), and Focus Side Bar outside macOS (Ctrl+0 resets the zoom).
        const QStringList keyless{QStringLiteral("edit_keybindings"), QStringLiteral("default_settings"), QStringLiteral("import_theme"), QStringLiteral("select_theme"), QStringLiteral("toggle_whitespace"), QStringLiteral("prompt_open_folder"),
                                  QStringLiteral("git_file_history"), QStringLiteral("git_blame"), QStringLiteral("git_line_history"),
                                  // MR-05: neither has it.
                                  QStringLiteral("show_repositories"),
                                  // JS-03: Sublime formats with packages.
                                  QStringLiteral("format_json"), QStringLiteral("minify_json"),
                                  QStringLiteral("close_folder"), QStringLiteral("reveal_in_side_bar"),
                                  QStringLiteral("system_integration"), QStringLiteral("install_command"),
                                  QStringLiteral("zoom_window"), QStringLiteral("bring_all_to_front"),
                                  QStringLiteral("connect_to_server"), QStringLiteral("reconnect"),
                                  QStringLiteral("disconnect"), QStringLiteral("load_remote_images"), QStringLiteral("toggle_markdown_appearance"), QStringLiteral("toggle_image_preview"),
                                  QStringLiteral("always_load_remote_images"),
                                  // G-02, G-08: neither Sublime nor VS Code has keys for these.
                                  QStringLiteral("split_left"), QStringLiteral("split_up"),
                                  QStringLiteral("layout_column_and_rows"),
                                  // WS-02: Sublime and VS Code have no keys for these either.
                                  QStringLiteral("open_file_in_new_window"), QStringLiteral("open_folder_in_new_window"),
                                  QStringLiteral("connect_to_server_in_new_window"),
                                  // R-30: neither has VS Code (on Windows only).
                                  QStringLiteral("open_wsl_folder"), QStringLiteral("open_wsl_folder_in_new_window"),
                                  QStringLiteral("compare_with"), QStringLiteral("move_to_window"),
                                  QStringLiteral("theme_sample"), QStringLiteral("about"), QStringLiteral("compare_with_base"),
                                  // HX-11..HX-15: the hex editor's tools, from the Bytes menu and the palette.
                                  QStringLiteral("toggle_hex_inspector"), QStringLiteral("hex_copy_as_hex"),
                                  QStringLiteral("hex_copy_as_c"), QStringLiteral("hex_copy_as_python"),
                                  QStringLiteral("hex_copy_as_base64"), QStringLiteral("hex_copy_as_escaped"),
                                  QStringLiteral("hex_fill"), QStringLiteral("hex_insert"), QStringLiteral("hex_operation"),
                                  QStringLiteral("hex_reverse"), QStringLiteral("hex_swap_16"), QStringLiteral("hex_swap_32"),
                                  QStringLiteral("hex_swap_64"), QStringLiteral("hex_checksums"),
                                  // HX-18: how the bytes are shown.
                                  QStringLiteral("hex_group_1"), QStringLiteral("hex_group_2"), QStringLiteral("hex_group_4"),
                                  QStringLiteral("hex_group_8"), QStringLiteral("hex_decimal_offsets"),
                                  QStringLiteral("hex_encoding_ascii"), QStringLiteral("hex_encoding_latin1"),
                                  QStringLiteral("hex_encoding_utf8"), QStringLiteral("hex_encoding_ebcdic"),
                                  // HX-26, HX-35, HX-37.
                                  QStringLiteral("hex_base_address"), QStringLiteral("hex_follow_16"),
                                  QStringLiteral("hex_follow_32"), QStringLiteral("hex_follow_64"), QStringLiteral("hex_back"),
                                  QStringLiteral("hex_forward"), QStringLiteral("hex_binary"), QStringLiteral("hex_byte_colours"),
                                  // HX-32, HX-34.
                                  QStringLiteral("hex_relative_search"), QStringLiteral("hex_char_table"), QStringLiteral("hex_no_char_table"),
                                  QStringLiteral("hex_open_records"), QStringLiteral("hex_export_ihex"), QStringLiteral("hex_export_srec"),
                                  QStringLiteral("hex_picture"), QStringLiteral("hex_disassemble"),  // HX-31, HX-24
                                  QStringLiteral("hex_yara"),  // HX-27
                                  // HX-28, HX-29, HX-33.
                                  QStringLiteral("hex_xor_key"), QStringLiteral("hex_decode_auto"), QStringLiteral("hex_decode_zlib"),
                                  QStringLiteral("hex_encode_zlib"), QStringLiteral("hex_decode_deflate"), QStringLiteral("hex_encode_deflate"),
                                  QStringLiteral("hex_decode_gzip"), QStringLiteral("hex_encode_gzip"), QStringLiteral("hex_decode_xz"),
                                  QStringLiteral("hex_encode_xz"), QStringLiteral("hex_decode_lzma"), QStringLiteral("hex_encode_lzma"),
                                  QStringLiteral("hex_decode_base64"), QStringLiteral("hex_encode_base64"), QStringLiteral("hex_decode_hex"),
                                  QStringLiteral("hex_encode_hex"), QStringLiteral("hex_insert_file"), QStringLiteral("hex_save_selection"),
                                  QStringLiteral("hex_create_ips"), QStringLiteral("hex_create_bps"), QStringLiteral("hex_apply_patch"),
                                  // HX-17.
                                  QStringLiteral("hex_add_bookmark"), QStringLiteral("hex_next_bookmark"),
                                  QStringLiteral("hex_prev_bookmark"), QStringLiteral("hex_clear_bookmarks"),
                                  // HX-20.
                                  QStringLiteral("hex_statistics"), QStringLiteral("hex_strings"), QStringLiteral("hex_structure"),
                                  // RM-02: looked at now and then (the status bar's field opens it too).
                                  QStringLiteral("show_resource_monitor"),
                                  // TM-02: where the terminal goes, now and then.
                                  QStringLiteral("terminal_panel_bottom"), QStringLiteral("terminal_panel_left"),
                                  QStringLiteral("terminal_panel_right"), QStringLiteral("terminal_panel_top"),
                                  QStringLiteral("terminal_to_tab"), QStringLiteral("terminal_to_panel"),
                                  // TK-01: once, to make the file.
                                  QStringLiteral("configure_tasks"),
                                  // TB-11: from the menu or the palette.
                                  QStringLiteral("insert_table"), QStringLiteral("git_pull_request_comments")};
        for (const CommandRegistry::Command& c : w.commands().commands()) {
            if (keyless.contains(c.id)) continue;
            if (c.id == QLatin1String("exit") && Keymap::currentPlatform() == QLatin1String("windows")) continue;
            if (c.id == QLatin1String("focus_side_bar") && Keymap::currentPlatform() != QLatin1String("macos")) continue;
            if (c.id == QLatin1String("minimize") && Keymap::currentPlatform() != QLatin1String("macos")) continue;
            // WS-09: on macOS the system goes from window to window (Command+`).
            if ((c.id == QLatin1String("next_window") || c.id == QLatin1String("prev_window")) &&
                Keymap::currentPlatform() == QLatin1String("macos"))
                continue;
            QVERIFY2(!Keymap::defaults().keysFor(c.id).isEmpty(), qPrintable(c.id));
        }
    }

    void sublimeKeysOnEachSystem() {
        auto keysOn = [](const QString& platform, const QString& command) {
            Keymap k;
            QStringList problems;
            k.add(*Keymap::parse(Keymap::defaultsJsonc(), &problems, platform));
            return k.keysFor(command);
        };
        // On macOS "Ctrl" is Command and "Meta" Control.
        QCOMPARE(keysOn(QStringLiteral("macos"), QStringLiteral("goto_line")), QList{keys("Meta+G")});
        QCOMPARE(keysOn(QStringLiteral("windows"), QStringLiteral("goto_line")), QList{keys("Ctrl+G")});
        QCOMPARE(keysOn(QStringLiteral("linux"), QStringLiteral("find_next")), QList{keys("F3")});
        QCOMPARE(keysOn(QStringLiteral("macos"), QStringLiteral("swap_line_up")), QList{keys("Meta+Ctrl+Up")});
        QCOMPARE(keysOn(QStringLiteral("windows"), QStringLiteral("redo")), (QList{keys("Ctrl+Y"), keys("Ctrl+Shift+Z")}));
        QCOMPARE(keysOn(QStringLiteral("windows"), QStringLiteral("exit")), QList<QKeySequence>());
        QCOMPARE(keysOn(QStringLiteral("linux"), QStringLiteral("find_under_expand_skip")), QList{keys("Ctrl+K, Ctrl+D")});
    }

    void problemsAreReportedOneBindingAtATime() {
        QStringList problems;
        const auto bindings = parse(R"([
            { "keys": "Ctrl+Shift+Y", "command": "duplicate_line" },
            { "keys": "Ctrl+Bogus", "command": "save" },
            { "keys": "Ctrl+T", "comand": "save" },
            { "keys": "Ctrl+T", "command": "save", "platform": "beos" },
            { "keys": "", "command": "save" },
            { "keys": "Ctrl+T", "command": 3 },
            "Ctrl+T",
        ])", &problems);
        QVERIFY(bindings);
        QCOMPARE(bindings->size(), 1);
        QCOMPARE(bindings->first().command, QStringLiteral("duplicate_line"));
        QCOMPARE(problems.size(), 7);  // the misspelt field also leaves "command" missing
        QVERIFY(problems[0].startsWith(QStringLiteral("binding 2: \"Ctrl+Bogus\" is not a key combination")));
        QVERIFY(problems[1].startsWith(QStringLiteral("binding 3: \"comand\" is not a field")));
        QVERIFY(problems.join(u'\n').contains(QStringLiteral("binding 4: \"platform\" must be")));
        QVERIFY(problems.last().startsWith(QStringLiteral("binding 7: must be an object")));
        // Not a list at all.
        problems.clear();
        QVERIFY(!parse(R"({"keys": "Ctrl+T"})", &problems));
        QCOMPARE(problems.size(), 1);
        problems.clear();
        QVERIFY(!parse("[ { \"keys\": ", &problems));
        QVERIFY(problems.first().contains(QStringLiteral("line")));
    }

    void userBindingsGoOnTop() {
        Keymap k = Keymap::defaults();
        QStringList problems;
        k.add(*parse(R"([
            { "keys": "Ctrl+Shift+Y", "command": "duplicate_line" },
            { "keys": "Ctrl+D", "command": "duplicate_line" },
            { "keys": "Ctrl+L", "command": "" },
            { "keys": "Ctrl+M", "command": "toggle_comment", "platform": "beos" },
        ])", &problems));
        QCOMPARE(problems.size(), 1);  // "beos"
        // The user's keys first (the menu shows those), then the defaults that are left.
        QCOMPARE(k.keysFor(QStringLiteral("duplicate_line")),
                 (QList{keys("Ctrl+Shift+Y"), keys("Ctrl+D"), keys("Ctrl+Shift+D")}));
        // Ctrl+D lost its old command, and Ctrl+L has none.
        QVERIFY(k.keysFor(QStringLiteral("find_under_expand")).isEmpty());
        QVERIFY(k.keysFor(QStringLiteral("expand_selection_to_line")).isEmpty());
        QCOMPARE(k.commandFor(keys("Ctrl+L")), QString());
        // Within one file, the later binding of the same keys wins.
        Keymap twice;
        twice.add(*parse(R"([{ "keys": "F5", "command": "save" }, { "keys": "F5", "command": "save_all" }])", &problems));
        QCOMPARE(twice.commandFor(keys("F5")), QStringLiteral("save_all"));
    }

    // The window: menus get the keys, and saving keybindings.jsonc changes them at once.
    void windowFollowsTheFile() {
        MainWindow w;
        QAction* duplicate = w.commands().action(QStringLiteral("duplicate_line"));
        QVERIFY(duplicate);
        QCOMPARE(duplicate->shortcut(), keys("Ctrl+Shift+D"));
        QCOMPARE(w.commands().action(QStringLiteral("unfold_all"))->shortcut(), keys("Ctrl+K, Ctrl+J"));

        const QString file = w.settings()->keybindingsPath();
        QCOMPARE(QFileInfo(file).absolutePath(), QFileInfo(path_).absolutePath());
        QVERIFY(writeFile(file, R"([{ "keys": "F9", "command": "duplicate_line" }, { "keys": "Ctrl+Shift+D", "command": "" }])"));
        QTRY_COMPARE_WITH_TIMEOUT(duplicate->shortcuts(), QList{keys("F9")}, 5000);

        // A command that does not exist is reported; the rest apply.
        QVERIFY(writeFile(file, R"([{ "keys": "F9", "command": "duplicate_lines" }, { "keys": "F8", "command": "join_lines" }])"));
        QTRY_COMPARE_WITH_TIMEOUT(w.commands().action(QStringLiteral("join_lines"))->shortcut(), keys("F8"), 5000);
        const QString message = w.currentDocument()->infoBar()->text();
        QVERIFY2(message.contains(QStringLiteral("keybindings.jsonc")) &&
                     message.contains(QStringLiteral("binding 1: \"duplicate_lines\" is not a command")),
                 qPrintable(message));
        QCOMPARE(duplicate->shortcut(), keys("Ctrl+Shift+D"));  // back to the default

        // A broken file keeps the bindings that worked.
        QVERIFY(writeFile(file, R"([{ "keys": "F8", )"));
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument()->infoBar()->text().contains(QStringLiteral("line")), 5000);
        QCOMPARE(w.commands().action(QStringLiteral("join_lines"))->shortcut(), keys("F8"));

        // Fixed: the message goes away.
        QVERIFY(writeFile(file, "[]"));
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument()->infoBar()->text().isEmpty(), 5000);
        QCOMPARE(w.commands().action(QStringLiteral("join_lines"))->shortcut(), keys("Ctrl+J"));
    }

    // K-07b: keys that take another's place are told: a user binding over a default one, two
    // user bindings with the same keys, keys the system keeps for itself.
    void keysThatTakeAnothersPlace() {
        MainWindow w;
        const QString file = w.settings()->keybindingsPath();
#ifdef Q_OS_MACOS
        const char* reserved = "F11";
#else
        const char* reserved = "Alt+Tab";
#endif
        QVERIFY(writeFile(file, QStringLiteral(R"([{ "keys": "Ctrl+S", "command": "new_file" },
                                                   { "keys": "Ctrl+Alt+Shift+T", "command": "undo" },
                                                   { "keys": "Ctrl+Alt+Shift+T", "command": "redo" },
                                                   { "keys": "%1", "command": "save_all" }])")
                                    .arg(QLatin1String(reserved))
                                    .toUtf8()));
        QTRY_VERIFY_WITH_TIMEOUT(!w.currentDocument()->infoBar()->text().isEmpty(), 5000);
        const QString message = w.currentDocument()->infoBar()->text();
        QVERIFY2(message.contains(QStringLiteral("binding 1:")) && message.contains(QStringLiteral("runs \"new_file\" instead of \"save\"")),
                 qPrintable(message));
        QVERIFY2(message.contains(QStringLiteral("bindings 2 and 3 both use")), qPrintable(message));
        QVERIFY2(message.contains(QStringLiteral("(\"save_all\") is the system's")), qPrintable(message));
        // The bindings apply all the same.
        QCOMPARE(w.commands().action(QStringLiteral("new_file"))->shortcut(), keys("Ctrl+S"));
        // Taking keys away on purpose is not told.
        QVERIFY(writeFile(file, R"([{ "keys": "Ctrl+S", "command": "" }])"));
        QTRY_VERIFY_WITH_TIMEOUT(w.currentDocument()->infoBar()->text().isEmpty(), 5000);
    }

    // File → Key Bindings… creates the file with every default commented out: nothing changes.
    void openKeybindingsCreatesTheTemplate() {
        MainWindow w;
        QVERIFY(w.openKeybindings());
        const QString file = w.settings()->keybindingsPath();
        QVERIFY(QFileInfo::exists(file));
        QCOMPARE(QFileInfo(w.currentDocument()->path()).absoluteFilePath(), QFileInfo(file).absoluteFilePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray content = f.readAll();
        QVERIFY(content.contains("// { \"keys\": \"Ctrl+D\", \"command\": \"find_under_expand\" },"));
        QStringList problems;
        const auto bindings = Keymap::parse(content, &problems);
        QVERIFY2(bindings && problems.isEmpty(), qPrintable(problems.join(u'\n')));
        QVERIFY(bindings->isEmpty());
        // Uncommenting one line works.
        QByteArray changed = content;
        changed.replace("// { \"keys\": \"Ctrl+J\", \"command\": \"join_lines\" },", "{ \"keys\": \"F7\", \"command\": \"join_lines\" },");
        QVERIFY(writeFile(file, changed));
        QTRY_COMPARE_WITH_TIMEOUT(w.commands().action(QStringLiteral("join_lines"))->shortcut(), keys("F7"), 5000);
        QVERIFY(w.commands().action(QStringLiteral("edit_keybindings")));
    }

    // Unbinding Ctrl/Cmd+D must leave it doing nothing, not Scintilla's "duplicate selection".
    void scintillaKeysDoNotComeBack() {
        EditorView e;
        e.setContent("ab");
        e.send(SCI_SETSEL, 0, 1);
        QTest::keyClick(&e, Qt::Key_D, Qt::ControlModifier);
        QTest::keyClick(&e, Qt::Key_L, Qt::ControlModifier);
        QTest::keyClick(&e, Qt::Key_U, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(e.content(), QByteArray("ab"));
    }

private:
    QTemporaryDir dir_;
    QString path_;
};

QTEST_MAIN(TestKeymap)
#include "tst_keymap.moc"
