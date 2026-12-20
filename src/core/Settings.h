// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

#include "core/HexTools.h"
#include "core/Theme.h"

namespace plumacode {

// The user's settings (C-01): resources/settings/default-settings.jsonc, then the user's
// settings.jsonc on top. Each key is checked on its own: a wrong value is reported and keeps
// the default, so a mistake never takes the other settings with it.
struct Settings {
    // T-20: Bundled, one of Theme::bundledThemes(), its id in themeFile.
    enum class ThemeChoice { System, Light, Dark, Dos, File, Bundled };
    ThemeChoice theme = ThemeChoice::System;
    QString themeFile;  // with ThemeChoice::File, as written (relative to the settings folder)

    // NF-09: the language of the interface. Applies when PlumaCode starts.
    enum class Language { System, English, Spanish };
    Language language = Language::System;

    QString fontFamily;  // empty: the system's fixed-width font
    double fontSize = 13;
    // F-10: macOS's font smoothing, which thickens the strokes. Off: thin, as in VS Code.
    // Applies when PlumaCode starts.
    bool fontSmoothing = false;

    int tabSize = 4;
    bool indentUsingSpaces = true;
    bool detectIndentation = true;
    bool autoCloseBrackets = true;
    bool bracketPairColorization = true;  // E-31: brackets coloured by pair, as in VS Code
    bool wordWrap = false;  // E-08: long lines wrap at the window's edge
    // E-30: spaces drawn as a faint dot and tabs as a line: nowhere, everywhere, or only in
    // the indentation (as Scintilla can; VS Code's "boundary" and "trailing" are near that).
    enum class Whitespace { None, All, Leading };
    Whitespace renderWhitespace = Whitespace::None;
    // C-06: how the code editor looks, as VS Code's editor.* settings of the same names.
    struct Display {
        bool lineNumbers = true;
        bool renderLineHighlight = true;  // the caret's line, in the theme's currentLine
        bool indentGuides = true;
        bool folding = true;              // the arrows to fold blocks
        bool matchBrackets = true;        // E-06: the bracket at the caret and its pair, underlined
        bool colorDecorators = true;      // E-09: colour codes on their colour
        bool scrollBeyondLastLine = true;
        QList<int> rulers;                // columns with a vertical line
        enum class Cursor { Line, Block };
        Cursor cursorStyle = Cursor::Line;
        int cursorWidth = 1;              // pixels, for the line
        bool cursorBlinking = true;
        bool smoothScrolling = true;      // SS-01: by pixels with a trackpad, a wheel's notches in a few frames
        bool operator==(const Display&) const = default;
    } display;
    int hexBytesPerRow = 16;  // HX-01: 0 fits as many as the width allows, in eights
    bool hexInspector = true;  // HX-11: the data inspector beside the hex view
    bool hexMinimap = true;    // HX-20: the entropy map beside it
    bool imagePreview = true;  // IM-01: image files (SVG, PNG…) open in the preview
    bool resourceUsageInStatusBar = false;  // RM-03: CPU and memory of PlumaCode in the status bar
    hextools::Display hexDisplay;  // HX-18: "hexGroupSize", "hexOffsets", "hexTextEncoding", "hexBits", "hexByteColours"
    bool hotExit = true;
    // K-06: the line of function keys at the bottom. None ("auto"): shown with the DOS theme.
    std::optional<bool> functionKeyBar;
    // MB-01 to MB-03: what goes at the right of the menu bar ("clock"), and the clock's format
    // (QDateTime's; empty: the system's short day, month and time).
    QStringList menuBarItems{QStringLiteral("clock")};
    QString clockFormat;
    // DG-01, DG-07, DG-14: the change marks in the margin, up to a document size (MB), and
    // which git reads the files' versions: the one inside PlumaCode or the system's.
    bool gutterDiff = true;
    int gutterDiffMaxSize = 20;
    enum class Git { Builtin, System };
    Git git = Git::Builtin;
    QString gitPath;  // the system's git; empty: "git" from the PATH
    bool gitPullRebase = false;  // GT-14: Pull rebases instead of merging
    int gitAutoFetch = 0;        // GT-14: minutes between fetches in an open repository window; 0: never
    // MR-01: in a folder that is not a repository, how many levels of subfolders are looked
    // into for repositories (0: none).
    int gitRepositoryScanDepth = 3;
    // GT-45: who changed the caret's line, in the status bar, as VS Code's
    // git.blame.statusBarItem (the same template variables).
    bool gitBlameStatusBar = true;
    QString gitBlameStatusBarTemplate = QStringLiteral("${authorName} (${authorDateAgo}) · ${hashShort}");
    // GH-09: the comments of the branch's pull request in the editor's margin.
    bool gitPullRequestComments = true;
    // MA-01..03: math in the text, as in Notepad3: the result of the selection in the status
    // bar, and "=?" (or "=" and Enter) writing the result.
    bool mathEvaluate = true;
    bool mathDecimalComma = false;  // "1,5" and ";" between arguments instead of "1.5" and ","
    // K-13: the open and save dialogs: the system's, or PlumaCode's own in the DOS way.
    bool dosFileDialog = false;

    // F-08, B-03, B-05: left out of the side bar, Goto Anything and Find in Files. Globs: one
    // without "/" matches a name at any depth, one with "/" a path from the folder.
    QStringList folderExcludePatterns;
    QStringList fileExcludePatterns;

    struct Markdown {
        bool sourceByDefault = false;
        double maxWidth = 0;  // 0: the theme's
        QString fontFamily;   // empty: the theme's
        double fontSize = 0;  // 0: the theme's
        bool remoteImagesAlways = false;
        // MD-10: where pasted and dropped images go, relative to the document (or absolute).
        QString attachmentsFolder = QStringLiteral("attachments");
        // TB-09: tables wrap long text in their cells (each can still say otherwise).
        bool wrapTables = false;
        bool operator==(const Markdown&) const = default;
    } markdown;

    // Phase 7: remote folders over SSH.
    struct Remote {
        QString ssh;       // the ssh program; empty: "ssh" from the PATH
        QString agentDir;  // R-12: where the agent goes on servers; empty: ~/.cache/plumacode/agent
        bool operator==(const Remote&) const = default;
    } remote;

    bool operator==(const Settings&) const = default;

    // The built-in defaults.
    static const Settings& defaults();
    static QByteArray defaultsJsonc();
    // C-06: every key the settings may have ("markdown.fontSize" for the sections' own).
    static QStringList knownKeys();

    // `jsonc` on top of `base`. nullopt if it is not a JSON object (with the error and its
    // line in `problems`); otherwise the settings, and one entry in `problems` for each key
    // that was ignored.
    static std::optional<Settings> fromJsonc(const QByteArray& jsonc, const Settings& base, QStringList* problems);

    // C-05: a setting left commented out with a value other than the one in effect
    // (`// "theme": "dark",`): changed, but the // is still there, so it does not apply.
    struct Commented {
        int line = 0;        // 1-based
        QString key;         // "theme", "markdown.fontSize"
        QString value;       // as written: "\"dark\""
        bool nested = false; // inside an object that is commented out too
    };
    // Those of `jsonc` that would change `effective` (its settings with `jsonc` applied) and that
    // are not set without the // elsewhere in it.
    static QList<Commented> commentedOut(const QByteArray& jsonc, const Settings& effective);

    // The theme to use: the chosen one, or the built-in one for the system's appearance.
    // `settingsDir` resolves a relative theme path. A theme file that cannot be loaded adds
    // a problem and falls back to the built-in theme.
    Theme resolveTheme(bool systemDark, const QString& settingsDir, QStringList* problems = nullptr) const;
};

}  // namespace plumacode
