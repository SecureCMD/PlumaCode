# PlumaCode

A fast, minimal, open source code editor for macOS, Windows and Linux, inspired by Sublime Text,
with an Obsidian-style live-preview Markdown editor, written natively in C++.

> **Status:** 2.0. The releases on GitHub are stable; problems and ideas are welcome in the
> issues.

## Install

From the [releases](https://github.com/SecureCMD/PlumaCode/releases):

- **macOS 12 or later** (Apple silicon and Intel): `PlumaCode-<version>-macOS.dmg`, signed and
  notarized. Drag PlumaCode to Applications.
- **Windows 10 (1809) or later**, x64: `PlumaCode-<version>-Windows-x64-Setup.exe` installs for
  you alone, without administrator rights, in English or Spanish; the `.zip` runs from any folder.
- **Linux:** the `.deb` for Debian 13 or Ubuntu 25.04 and later (it uses the system's Qt 6.8), or
  the `.AppImage` for any distribution with glibc 2.35 or later (Ubuntu 22.04, Fedora…), with
  Qt inside. Both run on X11 and Wayland.

## Goals

- **Fast:** instant startup, low memory usage, smooth typing in very large files. A JSON file
  of hundreds of MB keeps its colours and folding wherever you jump in it.
- **Simple:** works well out of the box; no plugins, no mandatory configuration.
- **Native:** C++20 and Qt 6. No Electron, no web views, no JavaScript.
- **Markdown live preview:** edit Markdown directly on the rendered document, switch to
  source with one keystroke. The file is never reformatted.
- **OS integration:** "Open with", Finder toolbar button and context menu on macOS, Explorer
  context menu on Windows, `.desktop` integration on Linux; make PlumaCode the default
  application for the file types you tick, from the app.
- **Accessible:** everything works from the keyboard, and screen readers (VoiceOver, NVDA,
  Orca) read the editor, its caret and selections, the panels and the dialogs.

## Looks

PlumaCode starts with the look of a DOS text screen: a blue editor in the colours of the old
blue IDEs, a cyan status bar, grey dialogs with blue fields and green buttons, double frames,
and the IBM VGA font everywhere. The fonts are a selection of VileR's
[Ultimate Oldschool PC Font Pack](https://int10h.org/oldschool-pc-fonts/), which come with
PlumaCode: `"fontFamily"` in the settings chooses another one (`"Px437 IBM EGA 8x14"`,
`"Px437 IBM BIOS"`…; the list is in the settings file). They are drawn at whole multiples of their
pixel size, where they stay sharp, and the zoom goes one multiple at a time. `"theme": "system"`
(or `"light"`, `"dark"`) and `"fontFamily": ""` go back to a modern look; **View → Select Theme…** goes through every theme there is
(the built-in ones and yours), showing each as you reach it, and Enter chooses it. The Markdown preview
keeps its proportional fonts.

Twenty-one popular VS Code themes come with PlumaCode, ready in **View → Select Theme…** without
downloading anything: One Dark Pro, Dracula, GitHub Dark and Light, Monokai, Tokyo Night (and
Storm and Light), Catppuccin Mocha and Latte, Night Owl (and Light), Nord, Gruvbox Dark and Light,
Ayu Dark, Mirage and Light, Solarized Dark and Light, and Cobalt2. In the settings they go by
name or id: `"theme": "dracula"`. They are MIT-licensed; their licences are in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

**View → Theme Editor…** (Cmd/Ctrl+K, Cmd/Ctrl+T) changes the colours and fonts while you see
them: every part of the theme is in a list (the editor, the syntax colours, the window, the terminal, the
fonts, the Markdown preview), each with a colour picker that has the 16 VGA colours, the
theme's own and a screen colour picker. Changes show at once in every window; **What Is
This?** and a click on anything finds what colours it. **View → Import Theme…** (or **Import…**
in the editor) also takes VS Code colour themes: the theme's `.json` (with the themes it
includes) or the whole extension, `.vsix`, choosing among its themes; and TextMate or Sublime
Text themes (`.tmTheme`), converted. **Save Theme…** writes your own theme
in `themes/` next to the settings, with only what you changed, and chooses it; a theme of your
own is changed in place, keeping your comments. Closing without saving goes back to the theme
you had. A theme file starts from a built-in one with `"base": "dos"` (or `"light"`, `"dark"`). It can
also have a `"light": {…}` and a `"dark": {…}` part, each with what changes when the system is in
that appearance; it may also set the editor's font (`"editor": {"fontFamily": …, "fontSize": …}`).

## Settings

**PlumaCode → Settings…** (Cmd+, on macOS, Ctrl+, elsewhere) opens your `settings.jsonc`, JSON
with comments, and beside it, read-only, the default settings with every setting explained (as
VS Code does; **Default Settings** in the menu opens them alone). Your file starts empty: copy
into it the settings you want to change and change their values. Settings apply as soon as you
save the file. A wrong value is reported in a bar above the document and only that setting falls
back to its default. A setting changed but left commented out (`// "theme": "dark",`) does not
apply: the bar says so when you save, with a button to remove the `//`.

The file lives in `~/Library/Application Support/PlumaCode/` on macOS, `%APPDATA%\PlumaCode\`
on Windows and `~/.config/PlumaCode/` on Linux. Set `PLUMACODE_SETTINGS=/path/to/settings.jsonc`
to use another one. The defaults are in
[`resources/settings/default-settings.jsonc`](resources/settings/default-settings.jsonc).

The interface is in English and Spanish: it follows the language of the system, or
`"language": "en"` / `"es"` in the settings (when PlumaCode starts again).

A folder can have settings of its own: `.plumacode/settings.jsonc` in it, with the same keys,
applies on top of yours in the window of that folder (an indentation, excluded files, the
change marks…).

## Key bindings

The keys are Sublime Text's defaults on each system. **File → Key Bindings…** opens your
`keybindings.jsonc`, next to `settings.jsonc`, with every default commented out. Copy a line,
remove the `//` and change its keys:

```jsonc
[
    { "keys": "Ctrl+Shift+Y", "command": "duplicate_line" },  // another key for a command
    { "keys": "Ctrl+K, Ctrl+K", "command": "delete_line" },   // two key presses in a row
    { "keys": "Ctrl+L", "command": "" },                      // unbind a key
]
```

On macOS, `Ctrl` means the Command key and `Meta` the Control key. A binding can be limited to
some systems with `"platform": "macos"` (or `"windows"`, `"linux"`, or a list). Your bindings
replace the default ones with the same keys and apply when you save. The command names and
their default keys are in
[`resources/keymaps/default-keybindings.jsonc`](resources/keymaps/default-keybindings.jsonc).
If one of your bindings takes the place of a default one, two of them use the same keys, or a
key is one the system keeps for itself (F11 on macOS, Alt+Tab…), a bar says so.

**Ctrl+Tab** (Control+Tab on macOS) lists the window's open documents by last use, as Atom and
VS Code do: keep Ctrl down and press Tab to go down the list (Shift+Tab goes up), then let go to
switch. A quick Ctrl+Tab goes back and forth between the last two. The order is kept with the
session, and the recent files already closed come after the open ones, to open again. The next
and previous tab
in their order are Ctrl+PgDown and Ctrl+PgUp (Command+Option+→ and ← on macOS).

### Without key combinations, as in MS-DOS

Alongside Sublime's keys, the whole window works as in an MS-DOS program:

- **F10**, or Alt (Option on macOS) pressed and released on its own, opens the menus; the arrows
  move through them, the underlined letter chooses an item without Alt, Enter runs it and Esc
  goes back. On macOS the menus are also inside the window, as on Windows and Linux.
- **F6** and Shift+F6 go zone by zone: the side bar, each group of tabs, the panel below them
  and the status bar; the zone with the focus is framed. Esc goes back to the document. In the
  status bar the arrows go from button to button and Enter chooses.
- **F1** Keys and Commands, **F2** Save, **F3** Find Next, **F5** the open documents, **F7**
  Find, **F8** Split, **F9** Open. On many Mac keyboards the F keys need `fn`, unless they are
  set as standard function keys in System Settings → Keyboard.
- With the DOS theme a line at the bottom shows what each key does where the focus is, as in
  Norton Commander; a click does it too. `"functionKeyBar": true` or `false` shows or hides it
  with any theme.
- The date and time at the right of the menu bar, which stays in full screen too: as the
  system's clock writes them (on macOS, with its options in Control Centre → Clock) and in the
  system's time zone. `"clockFormat"` changes how (`"HH:mm"`, `"ddd d MMM HH:mm:ss"`…);
  `"menuBarItems": []` hides them.

Closing PlumaCode never asks about unsaved changes: they are kept, with the open tabs, and
come back the next time it starts (set `"hotExit": false` to be asked instead). So does each
tab's undo history, as in Sublime Text: undo goes on where it was left, through the saved state.
A file that changed on disk meanwhile starts with no history; one with unsaved changes keeps it,
and stays modified. Recently opened files are in **File → Open Recent**.

**View → Command Palette…** (Cmd/Ctrl+Shift+P) runs any menu command by typing part of its
name: `dupl` for Line: Duplicate Line, `py` for Language: Python.

### Large files and JSON

Files of hundreds of MB open without blocking the window, and typing in them stays instant. A
JSON file is coloured only where it is shown, so jumping anywhere in one of hundreds of MB, or
of several GB, paints at once; its folding comes in the background. **Edit → Format JSON**
puts a value on each line, indented as the document is, and **Edit → Minify JSON** takes the
whitespace out; both run in the background (Cancel in the bar above the document) and one undo
takes them back. Only whitespace moves: strings, numbers and comments keep every byte. A text
file with a line of over 256 KB (a minified JSON or JavaScript file) opens in the large file
view, as does the result of minifying: the code editor lays a line out whole at every change,
which takes about 0.45 s a MB. Its bar offers **Format JSON**, which puts the text back in the
code editor, and **Open in the Code Editor**; undo goes back across both. A text file
that would take more than 60% of the computer's memory asks first, and opens in the large file
view instead (or the hex editor).

The **large file view** (**View → Large File View**, Ctrl+K L, or from that question) edits text files
of any size, larger than the memory too: it reads the file as it is shown, so a file of 20 GB
opens and jumps to its end at once and takes a few tens of MB of memory, and typing anywhere is
as fast as in a small file, even in a single line of hundreds of MB. Lines wrap at the width of
the window, colours come from the language's lexer from the start of each line shown, and the
lines are counted in the background (line numbers and **Go to Line** once they are). It has its
own Find bar (Cmd/Ctrl+F, F3), undo and redo, and saves a block at a time. It does not fold,
nor show changes from git, nor keep a copy for recovery of a file it reads from the disk (text
it holds in memory, such as a minified JSON, has one); text that is not UTF-8 shows as `\xNN`.

The status bar shows which of the two a text document is in, **Editor | Large File**, and a
click on the other half takes it there (as Ctrl+K L does), keeping the caret and the selection.
The tab of a document in the large file view is marked with ▤.
Unsaved changes go across too, and undo at the start goes back to the view they came from. Going
to the code editor with a line too long for it asks first.

### Changed lines

A narrow bar next to the line numbers marks the lines you changed, as in VS Code: green for
added lines, blue for modified ones, and a red triangle where lines were deleted. In a git
repository they are compared with the file's version in git (what `git add` left: once you add
a change, its mark goes), also for files on servers (asked to the server's git); outside git,
with the file as saved. A new
file git does not follow has no marks. **Find → Next Change** (Alt+F5) and **Previous Change**
(Alt+Shift+F5) go from one to the next; a click on a mark (or **Find → Show Change**) shows the
original lines under it, with **Revert** to put them back. The marks show on the scroll bar too. In the side bar, a file git sees changed has an M after its
name (an untracked one a U), and a folder with changes is tinted. `"gutterDiff": false` turns them off;
`"gutterDiffMaxSize"` (20 MB) is the largest document they are worked out for. Git is read by
libgit2, inside PlumaCode; `"git": "system"` uses the git of the PATH (or `"gitPath"`) instead.

### Math in the text

As in Notepad3: type `=?` after an expression to write its result in place of the `?`
(`(3+4)*5=?` gives `(3+4)*5=35`), or `=` and Enter to write it and go to a new line. Words in front
are skipped (`Rent: 950 + 3*45 =?`), currency signs left out, and only what follows the last
lone `=` counts, so results chain (`35*2=?` after it gives 70). Select an expression and its
result shows in the status bar, beside the position: a click copies it, a right-click shows it
in hexadecimal or binary. A column of numbers selected (several lines, or a rectangular
selection) gives its sum. **Edit → Copy Result of Selection** and **Replace Selection with
Result** do the same from the command palette. It works in the code editor and in the Markdown
view.

The expressions are Notepad3's, from both its 6.25 and 7.26 versions (which changed the engine,
and with it some results): `+ - * / ^` (also `**`, `×`, `÷` and `:`), `%` as a percentage
(`200*15%`) or, with a number after it, the remainder (`10 % 3`), `n!`, comparisons and logic
(`== = != <> < <= > >= && & || | !`), bits (`~ << >> <<< >>>`), `0x`, `0b` and `0o` numbers, `pi`,
`e`, `true` and `false`, `//` and `/* */` comments, and the functions (any case): `abs sqrt pow
exp ln log log10 sin cos tan cot asin acos atan atan2 sinh cosh tanh ceil floor round trunc sign
clamp even odd fac ncr npr tgamma min max sum average if ifs and or not iseven isodd iserr
bitand bitor bitxor bitnot bitlshift bitrshift bitlrotate bitrrotate mod rand`, Excel's money
functions (`pmt fv pv nper ipmt ppmt cumipmt cumprinc db effect nominal`), and `arabic`,
`bin2dec`, `oct2dec`, `hex2dec` and `numbervalue` of a text in quotes. As in both versions,
`2^3^2` is 64 and `-2^2` is 4. `"mathDecimalSeparator": ","` reads `1,5` (and `;` between the
arguments of a function) and writes results with a comma; `"mathEvaluate": false` turns off
`=?` and the status bar (the commands still work).

## Folders

**File → Open Folder…**, `plumacode some/folder` or dropping a folder on the window shows it
in the side bar (Open Folder and the recent folders use a new window unless the current one is
empty, as VS Code does) (Cmd/Ctrl+K, Cmd/Ctrl+B hides it). Folders and files matching
`folderExcludePatterns` and `fileExcludePatterns` in the settings are left out. The folder is
remembered with the session.

**Files in the tree:** right-click a file or a folder (or the empty space below them, to work on
the folder itself) for **New File…**, **New Folder…**, **Rename…** (F2), **Move to Trash**
(Delete, or Cmd/Ctrl+Backspace), **Copy Path**, **Copy Relative Path** and **Reveal in Finder**
(Show in Explorer, Open Containing Folder). A new file opens at once; a renamed file that is open
keeps its tab, now under its new name (a renamed folder's files too). In a folder on a server
there is no Trash: **Delete…** says so, and deletes for good.

Drag files and folders onto a folder to move them there; hold Option (Ctrl on Windows and Linux)
to copy them instead. Nothing is ever replaced: what has a name that is taken stays, and you are
told. Cmd/Ctrl-click or Shift-click selects several, to drag, delete or duplicate together.
**Duplicate** makes `name copy.ext` beside each (`name copy 2.ext` when that is taken). Files
dropped on the tree from Finder or Explorer are copied into the folder under the pointer (on a
server's folder too: they are sent there, folders with all they have); dragged from the tree to an
editor, they open.

**Undo** (Cmd/Ctrl+Z with the focus in the tree, or first in its right-click menu) takes back the
tree's last operation, then the one before: a move or rename goes back, what was made (new,
duplicated, copied) goes to the Trash, and what went to the Trash comes back. On a server, undoing
what was made deletes it for good, so it asks first; a server's deletions cannot be undone.

**Find → Goto Anything…** (Cmd/Ctrl+P) opens any file of the folder, or any open document, by
typing part of its path: `sbar` for `src/ui/SideBar.cpp`. Add `:42` to open it at line 42,
or type only `:42` to go to that line of the current document. Files that `.gitignore`
ignores are left out.

**Find → Find in Files…** (Cmd/Ctrl+Shift+F) searches every file of the folder (again without
what `.gitignore` ignores, binary files and files over 50 MB) and lists the matches by file as
they come. **Where** narrows it: `*.cpp, *.h` searches only those files, `-*.min.js` leaves
files out and `-build/` leaves folders out. A click on a result opens the file there; F4 and
Shift+F4 go to the next and previous result. As in VS Code, it is a view of the side bar,
**Search**, beside **Explorer** (the header switches them), and Find in the document (Cmd/Ctrl+F)
opens over the document instead, so the two are never confused.

**Replace in files:** with something in **Replace**, **Replace All** (Cmd/Ctrl+Alt+Enter) asks in
the view and then changes every match (`$1`… are a regular expression's groups); a result's
context menu replaces one match or those of its file. An open document is changed in its
editor, as one step to undo, and saved if it had nothing unsaved; other files are changed on
disk with only the matches touched (their line endings stay). On a server, only open
documents are changed.

**Filters on the results,** as `grep -v | grep -v`: type in **Filter results** and Enter, and the
matches whose line has that text go; the next filter works on what is left. `+text` keeps only
the lines with it, `path:components/` does the same with the files' paths, `/regex/` (or
`/regex/i`) takes a regular expression; a text is matched as written, quotes and spaces
included (`"autocomplete", true`). Each filter shows how many it left out; a click turns it off
and on, × removes it, and its context menu edits it (in the field: Enter keeps the change, Esc
leaves it). A result's context menu makes one at once from its line, its file or its folder.
They stay for the next searches until removed, and Replace All changes only what they leave.

**View → Word Wrap** (Alt+Z, Option+Z on macOS) wraps long lines at the edge of the window
instead of letting them go on to the right; the file does not change. It applies to every
document of the window, and the session remembers it. `"wordWrap": true` in the settings
turns it on by default.

**Colour codes** written as in CSS (`#RRGGBB`, `#RGB`, and with alpha `#RRGGBBAA`, `#RGBA`), in
code, settings or Markdown, are shown on their colour (blended with the background when they
have alpha), with black or white text, whichever reads better. A short code of digits only,
such as `#123`, is more often an issue number: it is a colour only with all its digits the
same (`#000`, `#333`). Codes inside a longer word or number are left as they are.

**Tabs that do not fit** are never cut short: the names stay whole, and the tabs that do not
fit go to a list that opens from one more tab at the end of the bar (it shows how many there are). The
current tab is always shown. In the list a click goes to a tab; drag one to reorder the list,
or drag it to the bar to put it there.

**View → Layout** splits the window into groups of tabs, in columns and rows as in VS Code.
**Split Right** (Cmd/Ctrl+\\) and **Split Down** (Cmd/Ctrl+K, Cmd/Ctrl+\\) show the current
document in a new group beside it: both groups show the same text and undo history, each with
its own caret and scrolling. Splits nest, so any grid can be made; the menu also has ready
layouts (one, two or three columns, two rows, a grid of four). Drag a tab to another group, or
near the edge of one to make a new group there (hold Option on macOS, Ctrl elsewhere, to show
the document there too instead of moving it). Ctrl+1 to Ctrl+9 move the focus to a group and
Ctrl+Shift+1 to 9 move the current file there (on macOS, Control); Cmd/Ctrl+K and an arrow
moves the focus to the group on that side, adding Shift moves the file. **Maximize Group**
(Cmd/Ctrl+K, Cmd/Ctrl+M) shows only the current group until Esc. A group left without tabs
closes. The session remembers the groups, their sizes and their tabs.

**File → New Window** (Cmd/Ctrl+Shift+N) opens another window, with its own folder and tabs;
**File → Open in New Window** opens a file, a folder or a server's folder in one, as does the
side bar's context menu. Each window is one folder, or files that are in no open folder: a
file opened from Finder, Explorer, the Dock or the `plumacode` command goes to the window that
has it open, else to the window of its folder, else to a new window (the active one if it is
empty), shared by the files opened together; a folder that has a window is shown there, and
any other folder opens in a new window unless the active one is empty. Closing a window with a folder keeps
its tabs, groups, side bar and, with hot exit, its unsaved changes with the folder, without
asking: opening the folder again brings them back. Quitting keeps every window for next time.
After a crash each unsaved document comes back in the window of its folder. The Dock menu
(macOS) and the taskbar button's Jump List (Windows) have New Window and the recent folders.

## Terminal

**Terminal → Toggle Terminal** (Alt+F12; on macOS also Control+`) opens your shell in a panel
at the bottom of the window; **New Terminal** (Alt+Shift+F12) opens another, as a tab of the
panel. The panel goes to any side (Terminal → Move to … Panel, or a right-click on a terminal or
on its tab), and a terminal can go among the documents as a tab of its own and back; moving it
does not restart the shell. It starts in the window's folder and uses the editor's font, and its
colours are the theme's: a theme's `"terminal"` section (background, text, cursor, selection and
the 16 ANSI colours, `"red"` to `"brightWhite"`), taken from a VS Code theme's `terminal.*`
colours when it is imported; the themes that come with PlumaCode have their own, and the DOS theme
is the prompt's grey on black.

On Windows (10 version 1809 or later) the terminal is a pseudo console (ConPTY) and the shell is
PowerShell 7 (`pwsh`) if it is installed, else Windows PowerShell, else `cmd.exe`. Copy and paste
are Ctrl+Shift+C and Ctrl+Shift+V, AltGr types its characters, and links count from the folder
the terminal started in (Windows does not tell another program's current folder).

In a folder on a server (over SSH), a terminal runs the shell **there**, as a login shell, over
the same connection as the folder: the agent opens it on the server, so nothing else needs
setting up. It starts in the folder, and closing it, or quitting, hangs it up. If the connection
drops, the terminal says so and keeps its text.

**Find** (Cmd/Ctrl+F with the focus in a terminal, or **Find…** in its right-click menu) looks
through the scrollback and the screen: every match is marked, the newest is selected, and Enter
goes up to older ones (Shift+Enter down, round at either end; Cmd+G and Cmd+Shift+G on macOS, F3
and Shift+F3 elsewhere, too). It can match case and take a regular expression; new output is
searched as it comes. Escape goes back to the shell. On Windows and Linux Ctrl+F is then no longer
the shell's.

**Links:** hold Cmd (Ctrl on Windows and Linux) and the file names and web addresses under the
mouse are underlined; a click opens the file in the editor, at its line and column when they come
with it (`src/main.cpp:12:5`, `main.cpp(12,5)`, Python's `File "tool.py", line 7`, git's
`b/src/main.cpp`), or the address in the browser. A file name counts only if the file is there,
from the folder the shell (or the program running in it) is in now.

### Tasks

A folder's commands, run in a terminal from **Terminal → Run Task** or by their own keys, are in
`.plumacode/tasks.jsonc` in it (**Terminal → Configure Tasks…** makes it, with an example):

```jsonc
[
    { "name": "Server", "command": "python manage.py runserver 8080", "keys": "F5" },
    { "name": "Tests", "command": "python test.py", "keys": "Ctrl+Shift+T", "cwd": "backend" },
]
```

Each task runs in a terminal of its own, named after it, and the same one every time: run again,
what is still running there (the server) is stopped first, as with Control+C. The terminal
stays open when the command ends, with its output. The focus stays where it was. A task's
`"keys"` win over the editor's own while the folder is open, also with the focus in a terminal
(`Ctrl` is Command on macOS, as in `keybindings.jsonc`). `"cwd"` is where it runs, relative to
the folder or absolute; `"platform"` (`"macos"`, `"windows"`, `"linux"` or a list) keeps a task
to some systems. The file is read again when it changes, and its problems are shown in the
window. In a folder on a server the tasks are the server's: they run in terminals there, and the
file is read again when it is saved in PlumaCode (changed otherwise, when the folder is opened
again).

The tasks are in the command palette too (`Run Task: Server`), and **Terminal → Run Last Task**
(Ctrl+F5, Command+F5 on macOS) runs again the one run last.

## Markdown

`.md` files open in the live preview: the text is shown formatted and the Markdown marks of the
line you are editing appear while the caret is on it. **View → Toggle Markdown Preview**
(Cmd/Ctrl+E), or the **Preview** / **Source** button in the status bar, switches to the plain
source and back, keeping the caret, the selection and undo; each file remembers its mode. The
file is saved exactly as written: PlumaCode never reformats it.

- **View → Outline** (Cmd/Ctrl+Shift+O) lists the headings; a click goes to one.
- The round button at the top right of the preview (a sun or a moon), or **View → Light or Dark
  Preview**, shows the preview light or dark whatever the theme; the editor keeps its colours.
  It applies to every document of the window, and the session remembers it.
- Links open with Cmd/Ctrl+click; one to another document opens it at the heading it names
  (`notes.md#set-up`), and, as on GitHub, `/docs/x.md` starts at the repository root, `notes`
  finds `notes.md` and a folder opens its README. Images show inline; pasting or dropping one
  saves it in an `attachments` folder next to the document
  (`"markdown": {"attachmentsFolder": …}`) and adds the link.
- SVG images are drawn as browsers draw them, also where Qt alone would not: colours from CSS
  custom properties (`var(--ink)`), light and dark styles (`prefers-color-scheme`, following
  the preview's appearance), colours with alpha, drop shadows and class rules. An image
  changed on disk, or saved after it was linked, shows again as it is now.
- Images from the internet are not loaded until you ask: click the placeholder to load them in
  that document, or always (`"markdown": {"remoteImages": "always"}`).
- **Tables** stay a grid while you edit them: type in the cells, Tab and Shift+Tab go from cell
  to cell (Tab in the last cell adds a row), Enter goes to the cell below, and a pipe you type
  is escaped. Drag a column's right border to resize it (double-click it to fit the text
  again). The table's menu (right-click, or the **⋯** button beside it) inserts and deletes
  rows and columns, aligns columns, wraps long text inside the cells so that rows grow instead
  of cutting it, sets the column widths, tidies up the Markdown, or lets you edit tables as
  Markdown. Wrapping and widths are kept in an HTML comment above the table
  (`<!-- plumacode:table wrap widths=20,50,30 -->`), which other Markdown programs ignore;
  nothing is written until you change them. To wrap every table, choose **Wrap Text in All
  Tables** in that menu (the setting `"markdown": {"wrapTables": true}`); a table can still say
  otherwise. Click at the left of a row, or at the top of a column, to select it whole
  (Shift+click or drag for more): Copy gives the cells as tab-separated text for a spreadsheet,
  Delete empties them, and the menu deletes them together. The menu also sorts the rows by a
  column, A to Z or Z to A (numbers by value, empty cells last). **Edit → Insert Table** (also in the command
  palette) starts a new one where the caret is, in the preview or in the Markdown source.
- Files over 5 MB open as source; the bar above them offers the preview anyway.
- `"markdown"` in the settings also sets the default mode, the column width and the font.

## Images

Image files open in a preview: SVG (also `.svgz`), PNG, JPEG, GIF, WebP, BMP, ICO and the other
formats Qt reads. **View → Toggle Image Preview**, Cmd/Ctrl+E or the **Preview** field of the
status bar switch to the code underneath (the code editor for an SVG, the hex editor for the
rest) and back; the preview shows unsaved edits, so an SVG can be edited and checked without
saving. The bar above the image zooms (− and +, Cmd/Ctrl + wheel or a pinch), fits the image in
the window or shows it at its actual size (keys `+`, `-`, `0` and `1`, or a double click), and
changes the backdrop behind transparent parts: checkerboard, light or dark. Drag to move around
an enlarged image; pixels stay square when enlarged. The status bar shows the size in pixels and
the zoom. SVG styles for dark mode are used on the dark backdrop. `"imagePreview": false` opens
images as before, as code or bytes.

## PDF documents

PDF files open in a preview drawn by [LaminaPDF](https://github.com/SecureCMD/laminapdf), our
own PDF engine, made for files ordinary viewers struggle with (engineering sheets with millions
of paths, huge scans, deep transparency). Pages come in one column, sharp tiles rendered on
several threads with a preview of every page meanwhile. The bar above them goes to a page (by
its number or its label, such as `iv`), zooms (− and +, Cmd/Ctrl + wheel or a pinch around the
pointer, Cmd/Ctrl + `+`, `-`, and Cmd/Ctrl+0 to fit the width), fits the width or the page,
finds text in every page (Cmd/Ctrl+F, Enter and Shift+Enter, with the count), shows night pages,
and hides or shows the side panel. Arrows, Page Up/Down, Space and Home/End move as in a reader.
Drag to select text and copy it, double-click a word; links go to their page, and ask before
opening a web address. **Toggle Image Preview** (Cmd/Ctrl+E) shows the file's bytes, as PDF
syntax in the code editor or in the hex editor.

For developers:

- **The point under the pointer in PDF units** in the status bar (`page 3: 72.00, 540.25 pt`),
  in user space with the page's rotation undone and the crop box's origin added; right-click
  copies it.
- **The side panel:** the outline; the document (PDF version, pages, fingerprint, encryption
  and permissions, damage the engine repaired and how, the information dictionary, viewer
  preferences, form scripts that are not run, and for the page its box, rotation, problems, what
  limits left out and its images with their size and place); the fonts, with those not embedded
  marked and the font each is drawn with (in red when there is none and the text is not drawn);
  layers to show and hide; the page's annotations; attachments to save; signatures, with the
  revision each signs, whether its byte range covers it and what changed afterwards (the bytes,
  not the certificate) and the revisions of incremental updates; the structure tree of a tagged
  file; form fields; the page's text as Markdown, JSON or plain text (**Open in New Tab**); and
  the XMP packet. Tabs a document has nothing for are left out.
- **Tiles:** the rendering overlay, every tile by state and the renderer's figures (render times,
  queue, memory).
- **Builds:** a file rewritten on disk (a LaTeX or report build) is shown again at the same
  page, once it has stopped changing and opens without repairs; the old one stays until then.

Fonts a PDF names but does not embed are drawn with the Liberation fonts, which come with
PlumaCode. `"imagePreview": false` opens PDFs as bytes, as before.

## Hex editor

Binary files open in the hex editor: each row shows its offset, its bytes in hexadecimal and the
same bytes as text. **View → Hexadecimal** (Ctrl+K, H) shows any document there and back as
text, with its unsaved changes; the bytes are those the file would have if saved now.

- Type hex digits in the hex column, or characters in the text one; Tab goes from one to the
  other. **Insert** (or View → Overwrite) switches between writing over the bytes and inserting
  them; Delete and Backspace remove bytes. What you typed or pasted since opening or saving
  shows in another colour, on a light band of it.
- The arrows, Page Up/Down, Home/End and Ctrl+Home/End move; Shift selects. Copy gives hex
  digits from the hex column (`4D 5A 90`) and text from the text one; pasting hex digits into
  the hex column gives those bytes.
- **Find** looks for bytes as text, as hex digits with `?` for any digit (`4D ?? 90`), or as a
  number (int8 to uint64, float, double, a Unix date; in either byte order). **Find All** lists
  every match; **Replace** (Find → Replace) changes one or all of them, as one undo step.
  **Go to Line** goes to an offset (`0x1F`, `1Fh`, `31`, or `+16`/`-16` from the caret). The
  status bar shows the offset and the byte.
- Files of any size open at once: over 64 MB they are read as they are shown, also on servers
  (only the parts you look at are read over the network; editing, finding, saving and the other
  tools read the rest first, or **Read All** does). `"hexBytesPerRow"` sets the bytes per row
  (16; 0 fits the window).
- The **data inspector**, at the right, shows the bytes at the caret as integers of 8 to 64 bits
  with and without sign, float and double, a UTF-8 character, a Unix date and bits, in little or
  big endian. Double-click a value to type another one; its bytes are written there. **Edit →
  Bytes → Data Inspector** hides it (`"hexInspector": false` hides it from the start).
- **Edit → Bytes** has the tools for the selected bytes: fill them with a pattern, insert bytes,
  XOR, AND, OR, add or subtract a pattern, reverse them or swap the byte order of 16, 32 or 64-bit
  values, copy them as hex digits, a C array, Python bytes, Base64 or an escaped string, and
  their **checksums** (CRC-32, MD5, SHA-1, SHA-256, SHA-512; of the whole file when nothing is
  selected).
- **Edit → Bytes → Show** sets how the window's hex editors show the bytes: grouped by 1, 2, 4
  or 8 in the hex column, offsets in decimal, the text column in ASCII, Latin-1, UTF-8 or EBCDIC
  (what you type there, copy or find as text uses it too), the bytes as **bits** (8 digits a
  byte; typing 0 or 1 changes one bit), and **colour by byte kind** (zero, printable ASCII,
  white space and control, above 0x7F). `"hexGroupSize"`, `"hexOffsets"`, `"hexTextEncoding"`,
  `"hexBits"` and `"hexByteColours"` set them from the start.
- **Addresses:** Edit → Bytes → Addresses → **Set Base Address…** says where the file's first byte
  is in memory (a firmware's load address, as `0x08000000`): the offsets, the lists and the status
  bar show addresses, and Go to takes them. **Follow 16/32/64-bit Pointer** goes to where the value
  at the caret points (in the inspector's byte order), and **Go Back** and **Go Forward** return,
  as in a browser. The session keeps the base address.
- **Convert:** Edit → Bytes → Convert decompresses or decodes the selection (or the whole file)
  as zlib, raw deflate, gzip, xz, LZMA, Base64 or hex digits (Automatic picks it from the first
  bytes), or compresses or encodes it, into a new document.
- **XOR keys:** Edit → Bytes → Find XOR Key… finds the single-byte keys that turn the bytes into
  the most text, or the repeating keys (up to 64 bytes) under which a text you know appears;
  each shows what the first bytes become, and XOR with the Key applies one.
- **Files and patches:** Edit → Bytes → Files and Patches inserts a file at the caret, saves the
  selection as a file, creates an **IPS** or **BPS** patch with the changes since the file was
  opened (BPS copies moved bytes from the original, so inserting does not make the rest a
  change), and applies a patch (BPS checks it is for these bytes).
- **Firmware:** Edit → Bytes → Files and Patches → **Open Intel HEX or S-Record…** opens such a
  file as the bytes it describes, at its base address (gaps filled with FF), and **Export as
  Intel HEX / S-Record…** writes the bytes back at the base address, keeping the start address.
- **Character tables:** Edit → Bytes → Show → **Character Table…** reads a `.tbl` file (`41=A`,
  `8283=the`, `*FE` for a new line) and the text column, typing, copying and finding text use it;
  the session keeps it. **Relative Search…** finds a word in an unknown encoding whose letters
  are in order (the bytes differ as the letters do), and makes a table from what it finds.
- **Compare binary files:** View → Compare With… on a document in hex (or with a binary file)
  opens the other beside it in hex too. The two are **aligned**, so bytes inserted or deleted in
  one do not make the rest differ: changed bytes are tinted, those only at the left or only at
  the right in their own colours, with a bar where the other has bytes this one lacks. They
  scroll together through the alignment, the status bar says how many bytes changed, were
  deleted and inserted, and Find → Next Change and Previous Change go from one run to the next
  in both. Edits align them again. Files over 64 MB are compared offset by offset.
- **Bookmarks:** Edit → Bytes → Add Bookmark… marks the selection (or the byte at the caret) with
  a colour and a note, shown when the mouse is over it. They are listed in the Bookmarks tab
  beside the inspector (Enter goes to one, double-click its note to change it, Delete removes
  it); Next and Previous Bookmark go through them. The session keeps them, and the caret.
- **Analysis:** a strip at the right maps the whole file's entropy (dark where a byte repeats,
  green for text and code, red for compressed or encrypted data; click to go there;
  `"hexMinimap": false` hides it). Edit → Bytes → **Byte Statistics…** shows the entropy and a
  histogram of the selection or the file, and **Extract Strings** lists the ASCII (or UTF-16)
  strings in the Strings tab, as `strings` does.
- **Structure:** a PNG, ZIP, ELF, PE (Windows), Mach-O, GIF, JPEG, BMP, RIFF (WAV, AVI, WebP),
  MP4/MOV/HEIF, PDF, SQLite, gzip, tar, Java class, DEX (Android) or WebAssembly file is read as
  its parts (chunks and the image header; the central directory and each file; ELF, program and
  section headers; DOS, COFF and optional headers and sections; load commands, segments and the
  architectures of a universal binary; markers and the scan data; boxes; objects from the
  cross-reference table; database pages; archive entries with their checksums; the constant
  pool, fields and methods; sections and exports), in the Structure tab (Edit → Bytes → Structure). Each part is tinted
  on its bytes; choosing one in the tree selects it; what does not fit (a bad CRC, an offset
  outside the file) shows in red.
- **YARA rules:** Edit → Bytes → YARA Rules… runs rules written (or opened from a `.yar` file)
  over the selection or the file: text strings with `nocase`, `wide`, `ascii` and `fullword`, hex
  strings with wildcards, jumps and alternatives, regular expressions, and conditions with
  counts, offsets, `at`, `in`, `of`, `filesize` and `uint16(0)`-style reads (not modules such as
  `pe`, nor loops). The results list each rule and its matches; Bookmark Matches marks them.
- **Disassembly:** Edit → Bytes → Show → Disassemble shows the bytes from the caret (or the
  selection) as instructions of x86 (16, 32, 64 bits, Intel or AT&T syntax), ARM, Thumb,
  AArch64, MIPS, RISC-V or PowerPC, in the side panel's Disassembly tab. For an ELF, PE or
  Mach-O executable the architecture and the addresses are the file's, and Entry Point starts
  there. Choosing an instruction selects its bytes; Go to Target (or Enter) follows a jump or
  a call, and Go Back returns.
- **Templates of your own:** describe a format in a `.hexstruct` file and the Structure tab
  reads the bytes with it, as it does the built-in formats. Put them in the `templates` folder
  next to your settings, or in a folder's `.plumacode/templates`, to have them listed under
  Format (and chosen by themselves when their `#pragma magic` matches); **Template…** reads
  with any file. A short example:

  ```
  #pragma name "Sprite sheet"
  #pragma magic 53 50 52 31 @ 0
  enum Mode : u8 { Indexed = 1, Rgb, Rgba }
  bitfield Flags { flipped : 1; animated : 1; frames : 6; }
  struct Sprite { u16 x; u16 y; u8 width; u8 height; char name[]; }
  struct Header {
      char magic[4];
      be u16 version;            // big endian, this field only
      Mode mode;
      Flags flags;
      u16 count;
      Sprite sprites[count];
      if (version >= 2) { u32 checksum; }
      u8 pixels[filesize - $];   // $: where reading is
  }
  Header header @ 0;
  ```

  Types: `u8`–`u64`, `s8`–`s64`, `float`, `double`, `char`, `bool`, and the `struct`, `enum`
  and `bitfield` types you declare (a struct may hold its own kind). Arrays take any count
  (`char name[]` ends at a zero byte), `if`/`else` chooses, `padding[n];` skips, `@` places a
  field. Expressions use the fields read before (`header.count`, `sprites[2].x`), `$`,
  `filesize` and the usual operators. A bad file gives a shorter tree; an error in the
  template says its line.
- **Bytes as an image:** Edit → Bytes → Show → Bytes as Image draws the bytes in the side panel's
  Image tab, a byte a grey pixel (or RGB, RGBA, a bit each), in rows of the width you choose, so
  tables, bitmaps and code stand out; a click goes to the byte.
- With a screen reader, moving the caret says the offset, the byte and its character, or the
  selection.

## Git

**Git → Open Repository** (Ctrl+K, G) opens the repository of the window's folder in a window
of its own, laid out as Tower: the branches at the left, the working copy's changed files in
the middle, and the chosen file's changes at the right.

- **Branches:** the local branches (in folders by prefix, as `feature/`), the current one
  marked, with how many commits each is ahead of (↑) and behind (↓) the branch it follows; each
  remote with its branches; the tags; the stashes. A field below filters them. A double click
  (or Enter) checks a branch out; on a remote branch, it checks out the local branch that
  follows it, or makes one. When changes in the working copy are in the way, PlumaCode offers
  to put them in a stash, switch, and put them back.
- **Changes:** each changed file with a letter for its state (M modified, A added, D deleted,
  R renamed, U untracked, C in conflict), as a list or a tree. Its changes show as a diff with
  the old and new line numbers, removed and added lines on their colours, the words that
  changed marked, and the file's syntax coloured; images are shown before and after. − and +
  show fewer or more lines around each change; changes in spaces can be ignored; Two Columns
  shows the old version at the left and the new at the right, lines aligned. A double
  click (or Open) opens the file in the editor at that line.
- **Staging:** each file has a check box: checked when all its changes are staged, half
  checked when some are. Click it, or press Space on the files selected, to stage or unstage
  them; the box above the list does all of them. A partly staged file's diff shows what is
  staged and what is not, each under its title. Every hunk has buttons at the right of its
  header: Stage Hunk (or Unstage Hunk) and Discard Hunk…; select some lines and they become
  Stage Lines and Discard Lines…, for only those lines. The same is in the diff's context menu.
- **Discarding:** the list's context menu discards whole files (after asking): they go back
  to how they are in the last commit, and new files go to the trash.
- **Committing:** below the list, the subject (its length turns amber past 50 characters and
  red past 72), a description, Amend last commit (which fills in the last commit's message),
  and the button with how many files go in; Cmd/Ctrl+Enter commits. The repository's hooks run,
  and when one stops the commit its output is shown as it wrote it.
- **Fetch, Pull and Push** in the toolbar (Ctrl+Shift+F, Ctrl+Shift+P, Ctrl+Shift+U): Pull and
  Push say how many commits they would bring or send. While they run, the status bar shows
  git's progress and a Cancel button. Pull merges, or rebases with `"gitPullRebase": true`; when
  changes in the working copy are in the way it offers to stash them and put them back. A
  branch's first Push publishes it and makes it follow the remote branch. A push the remote
  turns down says to pull first. Credentials come from git itself (the SSH agent, the system's
  credential manager); when git needs a user name, a password or a passphrase, PlumaCode asks
  in a dialog and keeps nothing. `"gitAutoFetch"` fetches every so many minutes while the
  window is open.
- **History:** History in the side bar lists the commits with the graph of branches, their
  branch and tag labels, subject, author, date and hash, loading more as you scroll (for
  repositories with hundreds of thousands of commits). Choose This branch or All branches, or
  search by message, author, commit or file. Choosing a branch or tag in the side bar shows its
  own history. A commit shows at the right with its whole message, author, date and parents
  (click one to go to it), the files it changed, and each file's diff.
- **Branches, tags, stashes and commits:** the side bar's context menu merges a branch into the
  current one, rebases the current one onto it, compares it with the current one (the commits
  each has that the other has not), makes a new branch or a tag there, renames, deletes (asking
  again when its commits are in no other branch, and optionally on the remote too), publishes,
  and follows or stops following a remote branch. Remote branches can be deleted on the
  remote; tags pushed and deleted. Stash… (toolbar, or the working copy's menu) puts the
  changes away with a message, new files included; a stash's menu applies, pops or deletes it,
  and choosing it shows its changes. A commit's context menu in the history makes a branch or a
  tag there, cherry-picks it into the current branch, reverts it, or resets the current branch
  to it (soft, mixed, or hard after asking twice).
- **Conflicts:** while a merge, rebase, cherry-pick or revert is half done, a bar above the
  files says so, with how many files are in conflict, and Continue and Abort (also for a
  git-flow finish that stopped). A file in conflict is resolved from its menu with mine, with
  theirs, or marked as resolved as it is; or opened in the editor, where each conflict's sides
  are tinted and buttons over it keep mine, theirs or both (one step of Undo). In a rebase,
  "mine" is your commit being put on top.
- **Undo** (Cmd/Ctrl+Z, or the toolbar's Undo): the last commit (its changes staged again),
  amend, switching branch, deleting a branch, staging and unstaging (files, hunks, lines),
  discarding (what was thrown away is kept in git first) and a merge, one at a time.
- **Reflog, file history and blame:** Reflog in the side bar lists where HEAD has been
  (commits, checkouts, resets), to find lost work. A changed file's menu has File History
  (across renames) and Blame: a window with each line, the commit that changed it last, its
  author and date; double-click a line to see its commit. From the editor: Git → File History,
  Blame, and Who Changed This Line (the commits that changed the caret's line, or the lines
  selected).
- **Blame in the status bar, as in VS Code:** the status bar says who changed the caret's line
  last, when and in which commit (`Ana (3 days ago) · 1a2b3c4d`), as soon as the caret moves;
  hover for the full date and the commit's subject, click to see the commit in the repository
  window. Lines typed and not yet in a commit say so. `"gitBlameStatusBar": false` hides it;
  `"gitBlameStatusBarTemplate"` takes VS Code's variables (`${authorName}`, `${authorEmail}`,
  `${authorDate}`, `${authorDateAgo}`, `${hash}`, `${hashShort}`, `${subject}`).
- **Opening a commit's files:** in a commit's detail, double-click a file (or press Return) to
  open it in the editor, as it is now, at its first change in that commit.
- **Submodules and worktrees** are listed in the side bar; double-click one to open it in its
  own window. Git → Recent Repositories opens the ones used lately.
- **Git-flow:** the Git-flow button in the toolbar sets it up (the production and development
  branches, which it makes if missing, and the prefixes), then starts features, releases and
  hotfixes (a release or hotfix proposes the next version from the tags) and finishes them:
  a feature is merged into development (with a merge commit, rebased first, or squashed); a
  release or hotfix into production, tagged, and into development; the branch is deleted
  unless kept, and everything can be pushed. The menu follows the branch you are on (on a
  feature, Finish and Publish), and lists other people's features to check out. When a finish
  stops with conflicts, resolve and stage them, then Git-flow → Continue (or Abort). It uses
  the same settings as the `git flow` command (`gitflow.branch.*`, `gitflow.prefix.*`), so a
  repository set up in a terminal works here and the other way round; nothing to install.
- **Activity:** the Activity button shows every command PlumaCode ran in the repository, with
  what git answered, to see what went wrong.
- **The branch in the status bar:** the editor's status bar shows the branch of the window's
  folder, a dot when there are changes, and ↑/↓. A click (or Git → Switch Branch…, Ctrl+K, B)
  lists the branches to switch to by typing part of the name. A file's or folder's context menu
  in the side bar has Open in Git.

The repository window runs the system's git (or `"gitPath"`), so hooks, credentials and your
git settings work as in the terminal. Without git it says where to get it. The window keeps
its size, its columns and its options between runs.

**A folder of projects:** a folder that is not a repository itself but holds several (each
project with its own `.git`) works too, as in VS Code. PlumaCode finds the repositories in its
subfolders, three levels down by default (`"gitRepositoryScanDepth"`; hidden folders,
`node_modules` and the excluded folders are skipped), and again when a project is cloned in or
removed. The status bar shows the current document's repository with its name
(`⎇ api: main ●`), and switching branch acts on it. Git → Open Repository lists them all with
their branch and changes, the current one first. In the side bar each project's folder shows
its branch, dimmed, and the changed files of every project are marked; Open in Git opens the
one that holds the file or folder. Search covers all of them, each with its own `.gitignore`.
**Repositories** in the side bar's header (or Git → Repositories of the Folder) lists them all
with their branch, changed files and how far each is from its remote branch (↑ to push, ↓ to
pull). **Fetch All** and **Pull All** run on every one, a few at a time; one that cannot (changes
in the way, conflicts, a password needed) is marked ⚠ with why, and the others go on. Enter or a
double click opens one in its window; its menu fetches or pulls just that one, or shows it in
the Explorer.

**Repositories on servers:** for a folder opened over SSH, Git → Open Repository (and the branch
in the status bar, File History, Blame…) works the same, running the server's own `git`
through PlumaCode's helper there. Everything happens on the server: fetch, pull and push use the
server's keys, SSH agent forwarding or credential helper, since PlumaCode cannot ask for
passwords there. Discarding a new file deletes it (a server has no trash; Undo brings it back).
The server needs git installed.

### Pull requests on GitHub

When a remote of the repository is on GitHub (github.com or a GitHub Enterprise server), the
repository window's side bar has **Pull Requests**, with how many are open:

- **Your account, with nothing to set up if you have one:** PlumaCode takes the token of the
  GitHub CLI (`gh auth login`), or the one git already pushes with over HTTPS (its credential
  helper: the macOS keychain, Git Credential Manager…), or `GH_TOKEN` / `GITHUB_TOKEN`. Without
  any, **Sign In to GitHub** takes a [token](https://github.com/settings/tokens/new?scopes=repo,read:org&description=PlumaCode)
  (classic, with the `repo` scope) and keeps it in git's credential helper, never in the
  settings.
- **The list:** open, closed or all, those that ask for your review and your own first, with the
  state of their checks and how many comments they have. It asks GitHub again every minute
  while the window is in front (what did not change costs nothing).
- **A pull request:** its description and its conversation in order — comments, reviews
  (approved, changes requested), the threads on lines of the code with their piece of the diff
  (resolved ones folded), commits pushed, closed and reopened —, its commits, its files (each
  one's diff, with the comments under their lines) and its checks (a double click opens one's
  log).
- **Commenting:** the box under the conversation takes Markdown (with Preview);
  Ctrl+Return (⌘Return) sends it. Reply in a thread on the code, quote a comment, and change or
  delete your own. **Close** and **Reopen**, also with a comment.
- **Opening one:** **New Pull Request…** (or a branch's context menu, or Git-flow on a
  feature): the base is develop for a git-flow feature and main for a release or hotfix (the
  repository's default branch otherwise), the title the commit's (or the branch's name), the
  description the list of its commits; reviewers, labels and draft. A branch GitHub does not
  have all of is pushed first.
- **Reviewing:** in Files, right-click a line (or select some) → Comment on This Line…: add it to
  your review, or send it at once. **Finish Review…** sends them with a summary, commenting,
  approving or asking for changes. **Resolve** a thread from the conversation.
- **Merging:** **Merge…** with a merge commit, squash or rebase (as the repository allows), and
  deleting the branch after. **Check Out** brings its branch here (a pull request from a fork
  becomes `pr/NUMBER`). **Ready for Review** for a draft.
- **In the editor:** when the branch checked out has an open pull request, its comments on the
  code show in the margin beside their lines (blue while the conversation is open, grey once it
  is resolved), where those lines are now, even after editing the file. Click one, or Git →
  Pull Request Comments, to read the thread under its line, reply, resolve it, go to the next or
  open the pull request. The setting `gitPullRequestComments` turns it off.

### GitHub Actions

**Actions**, below Pull Requests in the side bar, lists the repository's workflow runs, newest
first, of every branch or of the one checked out, and of every workflow or of one (disabled
workflows say so): each one's state (queued, running, passed,
failed, cancelled), workflow, what started it, branch and how long it took. Choosing one shows
its jobs and their steps with how long each has taken; what is running or failed is open, and a
double click opens a job's log on GitHub. Choosing a job shows its log below, without the times
and with its errors marked; a failed run opens at the failed job's first error. **Re-run Jobs**
runs the failed jobs or all of them again, optionally with debug logging, and a job's context
menu runs that job again; the status bar follows the new attempt. A run that ran more than once
lets you choose an earlier attempt to see its jobs and logs. **Cancel Run** stops one that is
running. **Run Workflow…**, with a workflow chosen, runs it by hand as the web's "Run workflow"
does: choose the branch, and fill in the inputs its file asks for there (text, yes/no, a choice,
a number); the status bar then follows the run. While something runs it asks GitHub again every few seconds (only while the window is in
front).

Merging a pull request in PlumaCode, or pushing, follows the runs of that commit and where it
is deployed (the jobs with an environment): the status bar says how they go
(`● GitHub Actions on develop: 1 of 2 running · 3 min 12 s · production ●`, then
`✓ … passed · production ✓` or `✗ … failed: CI`), and a click on it shows them in Actions.
Under a run's jobs are the deployments of its commit, with their environment and its address (a
double click opens it). When they finish while the window is not in front, the system says so
(Notification Centre on macOS, the desktop's notifications on Linux, a notice from the
notification area on Windows), and the Dock icon or taskbar button asks for attention.

## Folders on servers (SSH)

**File → Connect to Server…** opens a folder on another machine over SSH: type a host from your
`~/.ssh/config`, or `user@host:port`, and choose the folder. You can also run
`plumacode ssh://host/path/to/folder`. PlumaCode runs the system's `ssh`, so your keys, agent,
`ProxyJump` and the rest of `~/.ssh/config` work as in a terminal; passwords and new host keys
are asked in a dialog.

The first time, PlumaCode copies a small helper program (about 1 MB, for Linux, macOS or
FreeBSD on x86_64 or arm64) to `~/.cache/plumacode/agent` on the server, through the same
connection; nothing else is installed and nothing needs root. Then the side bar, Goto Anything,
Find in Files and the tabs work as with a local folder: the searching happens on the server, and
only the results come over the network. The status bar shows the connection; if it drops,
PlumaCode reconnects and keeps your unsaved changes (**File → Reconnect to Server** / **Disconnect
from Server**). `"remote"` in the settings sets another `ssh` or another folder for the helper.
The helper reads and writes files, searches, and runs the server's `git` for the repository
window; it runs no other program.

## Folders in WSL (Windows)

On Windows, **File → Open Folder in WSL…** opens a folder inside a WSL distribution (Ubuntu,
Debian…), as VS Code's WSL does: the same helper runs inside Linux, started with `wsl.exe`, so
the side bar, Find in Files and git use Linux's files and tools, without the slowness of
`\\wsl.localhost`. With several distributions it asks which one. Its folders are
`wsl://Ubuntu/home/me/project`, shown as `Ubuntu (WSL)`. Inside WSL, `plumacode .` opens the
current folder in PlumaCode (the installer's "Add the plumacode command to PATH", on by default,
makes it reachable there, as WSL adds Windows' PATH to its own). A `\\wsl.localhost\Ubuntu\…`
path, from the file dialog or Open With, opens the same way.

## Default application for file types

**System Integration…** (in the PlumaCode menu on macOS, in File elsewhere) opens a panel in
the window with the file types PlumaCode can open, in groups (text, Markdown, data and
configuration, web, code, shell and build, dotfiles). Tick one and PlumaCode opens those files
when you double-click them; untick it and they go back to the application they had. A group's
tick does all of it. **Check Again** reads what the system has, if it was changed elsewhere.

- **macOS:** by each extension's type in LaunchServices; extensions of the same type (`.yml`
  and `.yaml`) change together. Only the app in its bundle (`PlumaCode.app`) can do it.
- **Windows:** in your user's registry. If you chose another application for a type in
  Windows itself, only Windows can change that: its "Open with" window asks, choose PlumaCode
  with "Always". Programs and scripts Windows runs (`.bat`, `.cmd`, `.ps1`, `.js`, `.py`, `.pyw`)
  are not in the list: edit them with **Open with PlumaCode** in the right-click menu.
- **Linux:** in `~/.config/mimeapps.list`, as `xdg-mime` does, by MIME type. It needs
  `plumacode.desktop` installed (the `.deb` installs it).

## macOS

- **Finder:** on the startup disk, right click on files or folders → **Open in PlumaCode**;
  right click on the background of a folder → **New File…** (asks for the name, `.txt` by default, and opens it; a
  `.md` file opens in the live preview). macOS keeps the extension off until you turn it on:
  **PlumaCode → System Integration…** does it, and explains how to add the toolbar button.
  On the first start a bar in the window offers it. PlumaCode also appears in **Open With** for
  text files, source files and PDFs, without becoming their default application unless you choose it.
- **Terminal:** **PlumaCode → Install 'plumacode' Command…** links `/usr/local/bin/plumacode`.
  `plumacode file`, `plumacode .` (the current folder), `plumacode -n` (a new window) and
  `plumacode -w file` (waits until the tab is closed: `git config --global core.editor
  "plumacode -w"`). Files go to the PlumaCode that is running.
- **Window tabs:** windows follow the system setting *Prefer tabs when opening documents*, and
  **Window → Merge All Windows** turns them into tabs of one window.

## Windows

The installer lists PlumaCode in **Open with** for text and source files, without making it the
application of any of them (that is only done by hand, in **System Integration…**) and, if you tick it,
**Open with PlumaCode** to the right-click menu of files, folders and the background of a folder
(on Windows 11, under **Show more options**).

## Linux

The packages add PlumaCode to the applications menu, to **Open With** for text and source files,
and the `plumacode` command (`/usr/bin/plumacode` with the `.deb`).

## Building

Requirements:
- CMake 3.24 or later
- Ninja
- A C++20 compiler (Clang 15+, GCC 12+ or MSVC 2022)
- Qt 6.8 or later, with the `Core5Compat` module and the Linguist tools (on Debian and
  Ubuntu: `qt6-tools-dev qt6-l10n-tools qt6-translations-l10n`)

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release
```

If CMake cannot find Qt, pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<platform>`.

**Translations:** texts in the code are in English, inside `tr()` (or
`QCoreApplication::translate()` outside widgets). After adding or changing one, run
`cmake --build --preset release --target update_translations` and translate it in
[`translations/plumacode_es.ts`](translations/plumacode_es.ts) (with Qt Linguist, or by hand).
CI fails while a text has no Spanish.

Scintilla and Lexilla are downloaded automatically at configure time from their official
release tarballs, and verified by SHA-256. The tests also download the CommonMark and GFM spec
files (pass `-DPLUMACODE_BUILD_TESTS=OFF` to build offline without tests).

### Packaging for macOS

```bash
scripts/package-macos.sh
```

builds `build/dist/PlumaCode-<version>-macOS.dmg` and `.zip`: a universal app (Apple Silicon and
Intel) for macOS 12 or later, with Qt and the Finder extension inside. Without options it is
signed ad hoc, so the first time another Mac asks to allow it in System Settings → Privacy &
Security ("Open Anyway"). For a release:

```bash
xcrun notarytool store-credentials plumacode   # once: Apple ID, app-specific password, Team ID
scripts/package-macos.sh --sign "Developer ID Application: <name> (<team>)" --notarize plumacode
```

signs everything from the inside out with the Hardened Runtime, notarizes the `.dmg` and
staples the ticket, so Gatekeeper opens it without warnings. With an App Store Connect API key
instead of a keychain profile: `--notary-key AuthKey_XXXX.p8 --notary-key-id ID
--notary-issuer UUID`. Other options: `--qt`, `--min-macos`, `--arch`.

### Packaging for Windows

```powershell
scripts\package-windows.ps1 -Qt C:\Qt\6.8.3\msvc2022_64
```

builds `build\dist-windows\PlumaCode-<version>-Windows-x64.zip` (portable, with Qt and the
Visual C++ runtime) and, if [Inno Setup 6](https://jrsoftware.org/isinfo.php) is installed,
`PlumaCode-<version>-Windows-x64-Setup.exe` from `resources/windows/plumacode.iss`: it installs
without administrator rights, adds PlumaCode to "Open with" and, optionally, "Open with
PlumaCode" to the context menu of files and folders.

### Packaging for Linux

```bash
scripts/package-linux.sh deb                                    # on Debian 13, with its Qt
scripts/package-linux.sh appimage --qt ~/Qt/6.8.3/gcc_64        # on Ubuntu 22.04
```

The `.deb` uses the distribution's Qt (6.8 or later). The AppImage bundles Qt with the X11 and
Wayland plugins and runs on distributions with the glibc of the build machine or newer.

### Releases

Pushing a `v*` tag runs `.github/workflows/release.yml`: it builds every package, starts each
one on a clean system, and publishes the GitHub release with the notes of that version from
`CHANGELOG.md` (a tag such as `v0.9.0-beta` makes a prerelease). The macOS job signs and
notarizes with the certificate and API key stored in the `release` environment, which only
tags can use. A pull request labeled `ci:packages` builds and tests the packages without
publishing.

### App icon

`resources/icons/plumacode.svg` is the source. After changing it, `scripts/make-icons.sh`
(on macOS) renders the PNG sizes for Linux, `plumacode.ico` for Windows and `plumacode.icns`
for macOS next to it; commit the results.

### Tests

`ctest --preset release` runs:

| Test | What it checks |
|---|---|
| `commonmark_spec`, `gfm_extensions_spec` | Every example of the CommonMark 0.31.2 spec and the GFM extension examples (tables, task lists, strikethrough, autolinks) |
| `plumamd_pathological`, `plumamd_fuzz` | Inputs that make naive parsers quadratic; random inputs (source positions, chunked vs. whole-document parsing) |
| `tst_textfile` | Encodings, BOMs and line endings round-trip byte-exactly |
| `tst_fidelity` | A file opened in the Markdown view and saved is byte-identical, whatever happened in between |
| `tst_tables` | Tables edited in their cells: caret and clicks in every cell, keys, wrapping, widths, resizing with the mouse, the table menu, and undo |
| `tst_layout` | Click <-> cursor, keyboard navigation, checkboxes, IME, the incremental layout cache through random edits, and `#RRGGBB` codes on their colour |
| `tst_documenttab` | The code editor opens and saves files byte-exactly in every encoding and line ending; binaries need confirmation |
| `tst_mainwindow` | Tabs, opening and saving, unsaved-changes prompts, the status bar and its menus, dropped files, files changed or deleted on disk |
| `tst_textsearch` | Find and replace (plain, case, whole word, regular expressions and their groups), indentation detection, comment markers and shebangs |
| `tst_mathexpression` | Math in the text: every operator and function, the results of Notepad3 6.25 and 7.26 side by side, errors, the decimal comma, hexadecimal and binary, `=?` chains and selections |
| `tst_pdfview` | PDF documents: a file opens in the preview and is drawn, its source and back, find, links and the outline, the point under the pointer through rotation and crop box, the side panel (substituted fonts, the page's text, the document's facts), a file rebuilt on disk shown again at its page, a damaged one |
| `tst_mathintext` | `=?` and `=` + Enter in the code editor and the Markdown view, the selection's result in the status bar, the commands and the settings |
| `tst_editcommands` | Undo, auto-indentation, toggle comment, the find/replace and go-to-line bars, highlighting of every supported language, and `#RRGGBB` codes on their colour |
| `tst_sublimeedit` | Sublime-style editing: multiple selections (next occurrence, split into lines, carets above and below), line commands (duplicate, delete, move, join, insert), auto-closed brackets and quotes, matching bracket, and code folding |
| `tst_accessibility` | Screen readers get the editor's text in UTF-16 offsets (lines, words, characters), its caret and selections, can edit it, and hear changes; documents are named by their tab, and every button, field and list has a name in words |
| `tst_language` | The language follows the system or the `language` setting; in Spanish no menu item is left in English, and Qt's own texts are translated too |
| `tst_keymap` | Sublime's default keys on each system, the user's `keybindings.jsonc` (validated binding by binding and applied on save), and the command registry behind the menus |
| `tst_tasks` | A folder's `.plumacode/tasks.jsonc`: the fields, each wrong task told and left out (the rest kept), two tasks with one name or the same keys, the tasks of other systems, where each runs, and the file Configure Tasks makes |
| `tst_fuzzy` | Fuzzy matching for the command palette: characters in order, word starts and consecutive runs ranked first, speed |
| `tst_palette` | The command palette lists every menu item with its key, filters as you type, runs the chosen one, remembers recent commands and gives the focus back |
| `tst_session` | Closing keeps the tabs, their unsaved changes and their undo history without asking (hot exit) and brings them back with caret, scrolling and Markdown mode; recent files and commands are remembered |
| `tst_gitignore` | `.gitignore` syntax: git's wildmatch cases and the examples of gitignore(5), nested files |
| `tst_fileindexer` | Listing a folder's files in the background: `.gitignore` at every level, the repository's rules above the folder, excluded folders and files, 50 000 files in under a second |
| `tst_resultfilter` | Filters on Find in Files' results: how they are written (`+`, `path:`, `/regex/i`), a path's text at a name's start, and one after another |
| `tst_hexeditor` | The hex editor: scrolling by pixels with a trackpad, digits and characters over the bytes or inserted, one undo step per run of typing, the keys and clicks, the clipboard as hex or text, find as hex or text around the end, go to an offset, text and hex back and forth keeping unsaved changes (UTF-16, binaries verbatim), a 70 MB file opened in under a second and saved, the window's commands, and the session; the data inspector and editing through it, fill, insert and the operations as one undo step, checksums and copy as code, the Bytes menu only in hex; grouping, decimal offsets and encodings in the view, the window and the session; find with wildcards and numbers, find all, replace one and all; two files compared (differences by runs both ways, scrolling together, in the window with Next Change); bookmarks from the bar and the list, and through the session; the entropy map, statistics and strings; what a screen reader hears; a PNG's structure in the tree and on the bytes; a base address, following pointers back and forth; bits typed one at a time, byte colours, the bytes changed since saving; converting into a new document, XOR keys and their window, inserting files, saving the selection, patches made and applied; Intel HEX opened at its address and exported as S-records; character tables in the text column, find and the session, relative search and its window; the bytes as an image in each mode, clicks and edits; two files aligned (runs one by one from either side, scrolling through the alignment, aligning again after an edit, offset by offset over the limit); the disassembly tab (an executable from its entry point, an architecture chosen, Go to Target with and without a base address); YARA rules over the file and the selection, their window and the bookmarks of their matches; templates of one's own from the window's folders (by their magic), by hand, and with errors |
| `tst_remotewindow` (HX-21) | A large binary file on a server read as it is shown: blocks asked for and arriving, editing reading the rest, saving, reloading, finding after reading it all |
| `tst_remotewindow` (FT-03) | Files and folders of this machine copied into a server's folder (a taken name gets "copy"), and undone after asking |
| `tst_remotewindow` (TM-05, TK-03) | A terminal in a server's folder: the shell there, what is typed, its size, what runs in it and where (from the agent), Control+C and its end; the folder's tasks: Configure Tasks making the file on the server, read again when saved, a task run in a terminal there in its own folder |
| `tst_hextools` | The hex editor's tools: binary alignment (insertions, deletions and changes at random cover both files in order; periodic data; 32 MB in a moment; cancelling); the inspector's values in both byte orders and back (ranges, floats, UTF-8, dates), checksums against known ones and by blocks, the operations on bytes, bytes as code, the text column in each encoding (UTF-8 across rows, all of EBCDIC both ways), hex patterns with wildcards, histogram and entropy (and its map), strings in ASCII and UTF-16 across blocks |
| `tst_hexcodecs` | Decompressing data other programs made (zlib, deflate, gzip, xz, LZMA), cut short and damaged; every codec both ways; output limits against small files that expand hugely; IPS patches (run-length records, truncation, the "EOF" offset) and BPS ones (from a buffer with moved bytes, random changes, the wrong original, damage); XOR keys of one byte and from known text; disassembly in every architecture (all bytes covered, jump and call targets) and the test's own executable from its entry point; Intel HEX and S-record read (Wikipedia's examples, extended addresses, gaps, errors by line) and written; character tables and relative search across blocks |
| `tst_svgcss` | SVG rewritten so that Qt draws it as a browser does: CSS custom properties with fallbacks and nesting, light and dark `prefers-color-scheme` styles, colours with alpha as an opacity, `feDropShadow` expanded, stray `<clipPath>`s into `<defs>`, simple class rules into each element's style; plain SVG untouched |
| `tst_hexyara` | YARA rules: text, hex (nibble wildcards, jumps, alternatives) and regex strings with their modifiers, overlapping matches, every kind of condition, undefined values, earlier rules, and errors that say the line |
| `tst_gitparse` | git's output read: the working copy's status (renames, conflicts, submodules, untracked files, paths with spaces and UTF-8), branches with their upstream and ↑↓, tags, stashes, blame, submodules, worktrees, quoted paths, unified diffs (added, deleted, renamed, binary, mode changes, no newline at the end); the words that change between two lines; patches of a hunk or some of its lines, to stage, unstage or discard (counts, positions, new files, quoted paths) |
| `tst_gitrepository` | A repository made by the test, read with the system's git: status, branches, remotes, tags, stashes, changes from outside seen; switching branches with and without changes in the way, with a stash that comes back (or stays when it conflicts); a remote branch checked out as a local one; each kind of file's changes; files staged and unstaged (also before the first commit), lines of a hunk and of a new file staged and unstaged, lines and files discarded, a commit, an amended one and one a hook stops; fetch, pull (merge and rebase, with changes in the way stashed), push, a push turned down, a new branch published; git's user name and password questions answered through PlumaCode (as GIT_ASKPASS) or cancelled; the history in pages, of a branch, of all of them, searched by message and file, and a commit's detail (also the first one) |
| `tst_conflicts` | Conflict markers found (with and without diff3, CRLF, half markers left out) and resolved keeping one side or both |
| `tst_gitlog` | `git log` read (parents, decorations, UTF-8), and the graph of branches laid out in lanes: a straight history, a branch and its merge, two tips, and pages laid out as if all at once |
| `tst_gitflowplan` | git-flow without git: its settings read and written with the `git flow` command's keys, branches recognised, the next version from the tags, branch names checked, and the commands that start and finish features (merge, rebase, squash), releases and hotfixes (tags, pushing) |
| `tst_gitflow` | git-flow on a repository made by the test: set up, a feature, a release and a hotfix started and finished, a finish pushed (deleting the remote branch), a finish that stops with conflicts and goes on or is given up |
| `tst_gitremote` | A repository on a "server" (this machine through a fake `ssh` and the helper): found from a folder or a file, status, staging, diffs, commits, history, blame, discarding (deleting new files there), undo's saved files, a merge in conflict, git-flow's state kept on the server, fetch, pull and push, cancelling, the editor window's branch and Open Repository, the change marks and the tree's letters against the server's git, the caret line's blame in the status bar (also with text not saved), and a folder of projects there |
| `tst_gitwindow` | The repository window: the side bar and its filter, the changed files, a file's diff (numbers, colours, words, fewer lines around), switching branches with a double click and through the stash question; from the editor: the branch in the status bar, the list of branches, the window opened once, a file opened at its line; staging a file by its box, a hunk by its button and lines by a selection, the staged and not staged parts, a commit and an amended one from the composer, a hook's error, discarding a hunk and a file, the activity, the window's state kept; Push and Pull from the toolbar with their counts, the stash question on pull, the credentials dialog; the Git-flow menu as the branch changes, setting up, starting and finishing through the dialogs, the next version proposed; the history with its graph and labels, a merge's detail and files, a search, a branch's own history; a branch made, renamed and deleted (unmerged: asked again), a merge, a tag with a message made and deleted, a stash made with new files and popped, a cherry-pick, a revert, a hard reset, a comparison; the diff in two columns, aligned, read again in them; a merge with a conflict resolved with mine and continued, a rebase where mine is the commit on top, a cherry-pick aborted, the editor's conflict buttons, and Undo of staging, a commit, discarding, switching and deleting a branch; the reflog, a file's history past a rename, a line's history, blame (also from the editor's Git menu, and the caret's line in the status bar with its commit opened from it), a commit's file opened in the editor with a double click, a submodule and a worktree in the side bar |
| `tst_multirepo` | A folder of projects: the repositories found down to the depth set (not inside one found, nor in hidden folders, dependencies or excluded ones; a worktree's `.git` file; the limit), one cloned in and one removed, a folder inside a repository with a project below it; in the window, the current document's repository in the status bar, each project's branch and changed files in the side bar, a branch switched in a terminal, and Open Repository's list; the Repositories view: each one's state, Fetch All (how far behind each is), Pull All (one brought up to date, one with changes in the way marked and named), Enter opening one |
| `tst_colourcodes` | Colour codes found in text in their four forms (and what is not one), alpha blended with the background, and black or white text for each colour |
| `tst_hexpattern` | Templates of one's own: every kind of type and field, conditions, placement, expressions over earlier fields, errors with their line, and random bytes under a template that trusts them (no crash, no hang, fields within the file) |
| `tst_hextemplates` | The structure templates: PNG, ZIP, ELF, PE and Mach-O (and universal), GIF, JPEG, BMP, WAV, MP4, PDF, SQLite, gzip, tar, Java class, DEX and WebAssembly files made byte by byte read back as their fields, the test's own executable, and the same files cut short and damaged at random (every field within the file, no crash) |
| `tst_bytebuffer` | The hex editor's bytes: edits anywhere against a plain array, undo and redo, the saved state, large files read by blocks, search across edits, with wildcards, and replacing all as one step |
| `tst_gotoanything` | Goto Anything: the folder's files and open documents by fuzzy path, `name:line` and `:line`, the listing followed while open, under 50 ms per key press with 50 000 files |
| `tst_findinfiles` | Find in Files: Where filters, lines and columns (CRLF, UTF-8, long lines), binary and large files skipped, match limit, cancelling, the results panel and F4, filters on the results (Replace All only what they leave), first results in under a second with 50 000 files, and a window with that folder never stalls |
| `tst_bench2` | The 2.0's targets: a new window with 10 000 files painted in < 150 ms, memory per window and per view, a theme change in 4 windows of 8 groups in < 100 ms, typing with 100 MB in 4 groups within 16 ms |
| `tst_themeimport` | VS Code and TextMate themes converted to PlumaCode themes: the editor's colours, the syntax categories by scope, the window's and the terminal's colours; themes that include others; a VS Code extension's themes; zip archives |
| `tst_linediff` | The changed lines between two versions of a text: added, modified, deleted, several changes, too different, 10 MB quickly |
| `tst_changemarks` | The change marks: against the saved file and against git (libgit2 and the system's git), `git add` moves them, untracked files have none, every view shows them, Next/Previous Change, a git that cannot run, the size limit |
| `tst_themeeditor` | The theme editor: changes in every window at once, undo, redo, discard, saving a built-in theme as a new file with only the changes (and choosing it), changing a theme of your own in place with its comments, What Is This?, closing without saving |
| `tst_dosnav` | The window as in MS-DOS: F10 opens the menus (on macOS the copy inside the window, with letters that work without Option), F6 goes zone by zone and frames it, Esc goes back, the status bar with the arrows, the function key line by zone and its clicks, F5 the open documents, Ctrl+Tab the documents by last use (hold, Tab, let go) and then the recent files closed, the clock in the menu bar (format, the exact minute, on and off live) |
| `tst_mnemonics` | No two items of a menu, menus of the menu bar or controls of a panel share an underlined letter, in English and Spanish |
| `tst_splitview` | Groups of tabs in a grid: splitting, nesting, the group on each side, moving and dragging files between groups, the same document in two groups (one text, a caret each), sizes, maximizing, closing, the layouts, the session (including 1.0's), and tabs that do not fit (the list at the end of the bar, reordering, dragging back to the bar) |
| `tst_windows` | Several windows: new windows, open in a new window, Open Folder in a new window unless the window is empty, each path from the system to its window (loose files and folders to a new one), shared recent files, a window's state kept with its folder and brought back, quitting keeps every window with its unsaved changes, the session brings them all back, macOS window tabs |
| `tst_sidebar` | The side bar: opening a folder (menu, command line, session), folders first without the excluded ones, opening files with a click or Enter, hiding, revealing the current file; making, renaming and deleting files and folders from its menu (an empty folder's too), the open documents following; several selected, moved (never over another, never into itself), duplicated, copied, deleted with one question, and files dropped from another program; undo, the last first, with Cmd/Ctrl+Z in the tree |
| `tst_sublimekeys` | Sublime Text's 55 most used keys, pressed as on each system (files, tabs, editing, clipboard, selection, caret moves, find, folding, Goto Anything, groups), do what they do in Sublime; Alt+Z toggles word wrap |
| `tst_settings` | Settings are validated key by key (a mistake is reported and never takes the other settings with it), applied on save, and drive the theme, fonts, zoom, indentation and word wrap |
| `tst_imagepreview` | SVG and other image files open in the preview, over the code or the hex editor; Cmd/Ctrl+E goes back and forth; the preview shows unsaved edits and follows the text; zoom, fit and actual size; broken files say so; a reload keeps the mode; `"imagePreview": false` |
| `tst_markdowntabs` | Markdown files open in the live preview inside tabs; every table wrapped from the settings; Cmd/Ctrl+E is remembered per file; no Markdown work at startup; large files open as source; links (to headings of other documents too, from the repository root, to folders), Insert Table, outline, find and go to line in the preview; the preview light or dark from its button; no network without permission |
| `tst_fileopen` | Files macOS asks PlumaCode to open (Finder, the Dock, `open -a`), at launch or while it runs |
| `tst_urlscheme` | `plumacode://` URLs from the Finder extension are checked (paths, limits, actions); New File numbers taken names and never writes over a file; folders open with the side bar |
| `tst_finderintegration` | Whether the Finder extension is on (pluginkit's output) and the view that turns it on |
| `tst_systemintegration` | The file types offered are those the packages declare; Linux's `mimeapps.list` read and written; the System Integration panel's ticks; the first start's offer in the window |
| `tst_commandline` | The `plumacode` command: options, requests to the running PlumaCode, one instance at a time, `-w` waits until the tab is closed, installing the link |
| `finder_extension_bundle` | The app carries the Finder extension, signed with its sandbox (macOS) |
| `tst_recovery` | Unsaved work survives `kill -9`: a child process is killed and a new instance recovers its documents, each into the window of its folder |
| `tst_largefile` | A 100 MB file opens without blocking the interface; typing in it stays under 16 ms |
| `tst_lineindex` | The lines of a file too large to read whole, counted on another thread: the line of a position and the start of a line as the plain text says, before and after random edits; for JSON, whether each 64 KB point is inside a string |
| `tst_largeview` | The large file view: rows the same wherever their layout starts (in a line of 300 KB, with wide and invalid characters), typing, deleting, undo and redo, the keys, find, go to line, saving a block at a time; 200 MB open, jump and type at once; typing in a minified line of 50 MB under 16 ms |
| `tst_smoothscroll` | Scrolling by pixels with a trackpad and in a few frames with a wheel, back to whole lines on a key or another scroll, the focus coming back without moving the view, and what a frame costs |
| `tst_terminal` | The terminal: a shell's output, keys and their bytes, size, scrollback, title, bracketed paste, a program ending with a job behind, the theme's terminal colours, finding (the newest first, up and down, round, case, regular expressions, wide characters), file names with their lines and web addresses in the text; in the window, Find in a terminal, a Cmd/Ctrl-click opening a file at its line, the panel at every side, among the documents and back with the same shell, the right-click menus, closing; tasks run by their keys in a terminal of their own, again in the same one (what still runs stopped first), the file read again when it changes, Configure Tasks, the tasks in the command palette and the last one run again |
| `tst_jsonformat` | Format and Minify JSON: only whitespace moves (strings, escapes, comments, words kept apart), empty containers, JSON Lines, unbalanced brackets and unended strings refused with their line, a round trip, cancelling |
| `tst_hugejson` | JSON coloured only where it is shown: the colours and fold levels Lexilla gives reading the whole file, jumping around it and after edits, bracket pairs from the scan; 100 MB painted at its end in under 100 ms, folded in the background without stalls; a minified file of tens of MB on one line coloured near what is shown; Format JSON offered for it, cancelled, undone in one step, refused when broken; a file too large for the memory asks first (large file view, hex editor, as text, or not), and the large file view from the window (Edit menu, find, go to line, save, back to the code editor) |
| `plumamd_bench`, `startup_smoke` | Performance targets |

`cmake --preset asan && cmake --build --preset asan && ctest --preset asan` runs the same tests
(without the timing ones) under AddressSanitizer and UndefinedBehaviorSanitizer.

`tests/fuzz` has libFuzzer targets for everything that reads text or bytes from elsewhere, with
AddressSanitizer and UndefinedBehaviorSanitizer: `fuzz_math` (math in the text, a result read
back is the same number), `fuzz_markdown`, `fuzz_jsonc` (settings, themes, a value edited in
place), `fuzz_jsonformat` (valid JSON keeps its value), `fuzz_hex` (pattern-language templates,
YARA rules, Intel HEX and S-records, the file format templates), `fuzz_files` (zip, VS Code and
TextMate themes, SVG, text encodings), `fuzz_git` (status, refs, stashes, diffs and the patches
built from them, the log, conflict markers) and `fuzz_text` (regular expressions under a
deadline, .gitignore patterns, colour codes, line and word diffs). They need a clang with
libFuzzer (on macOS, LLVM's: `brew install llvm`):

```bash
cmake --preset fuzz -DCMAKE_CXX_COMPILER=$(brew --prefix llvm)/bin/clang++ -DCMAKE_C_COMPILER=$(brew --prefix llvm)/bin/clang
cmake --build --preset fuzz
build/fuzz/tests/fuzz/fuzz_math -max_total_time=600 corpus/math
```

```bash
build/release/tests/plumamd-spec build/release/spec/commonmark-0.31.2.txt --verbose
build/release/tools/plumamd-demo/plumamd-demo --dump-lines notes.md
```

## License

PlumaCode is released under the [MIT License](LICENSE).
Third-party components and their licenses are listed in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
