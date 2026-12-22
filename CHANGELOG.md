# Changelog

The notes of each GitHub release come from its section here (`scripts/release-notes.sh`).

## 3.14.2

The Windows installer leaves file types alone; full screen with a way out; a git crash fixed.

- **Windows, file types (#228):** the installer no longer touches any file type: it only lists PlumaCode in **Open with**. Versions up to 3.14.1 added it to each type's own key, `.bat` and `.cmd` among them, and Windows could then open batch files and their shortcuts with PlumaCode; the installer takes that out again. Making PlumaCode a type's application is only done by hand, in **System Integration…**, and programs and scripts Windows runs (`.bat`, `.cmd`, `.ps1`, `.js`, `.py`, `.pyw`) are not offered there.
- **Full screen:** a window left in full screen comes back out of it (on macOS it came back without its title bar's buttons and with no way out), **View → Toggle Full Screen** (Control+Command+F on macOS, F11 elsewhere) enters and leaves it, and ssh's and git's password questions show over the window even when PlumaCode is not the active application (they went behind it, unseen).
- **Command palette:** with nothing typed it lists every command again (the last ones, as About, were left out).
- **Git:** a crash (heap corruption) when a repository was let go while its reads waited in line and its folder was gone is fixed: one of them started on the way out and answered to the repository being destroyed.

## 3.14.1

PlumaCode in Finder's Open With menu for PDFs.

- **macOS:** PlumaCode is offered in Finder's **Open With** for PDF documents, as a viewer, without becoming their default application (thanks to @cHiv0rz).

## 3.14.0

PDF documents in a tab, drawn by our own engine, with tools for developers; math in the text, as in Notepad3; fixes from a fuzzing session.

- **PDF documents:** PDF files open in a preview drawn by LaminaPDF, our PDF engine: pages in one column drawn in tiles on several threads, page and zoom, fit width or page, find in every page, text selection from page to page (the pages scroll as you drag past the window) and copy, links, night pages. For developers: the point under the pointer in PDF units, and a side panel with the outline, the document's facts and repairs, the fonts (the substituted ones marked), layers, annotations, attachments, signatures and revisions, the structure tree, form fields, the page's text as Markdown or JSON, and XMP; a rendering overlay; and a file rebuilt on disk shown again at the same page.
- **Math in the text, as in Notepad3:** type `=?` after an expression to write its result (`(3+4)*5=?` gives `(3+4)*5=35`), or `=` and Enter. Select an expression to see its result in the status bar (a click copies it, a right-click shows it in hexadecimal or binary); a column of numbers gives its sum. Edit → Copy Result of Selection and Replace Selection with Result. Notepad3's operators and functions, those of its 6.25 version and of 7.26 (which changed its engine, and with it some results): percentages, `round`, `if`, `sum`, Excel's money functions and the rest. `"mathDecimalSeparator": ","` for `1,5`.
- **Find with regular expressions:** a pattern that backtracks without end (as `(a+)+` can) gives up on each line after a few milliseconds, not after 200 ms; Find Next over a document full of such lines froze PCRE2 for tens of seconds. `\C` (one byte, which can stop inside a UTF-8 character and then read outside the text) is no longer accepted. Found by fuzzing, as the rest of these.
- **Closing a window:** a crash when closing it, in the check for files changed on disk, is fixed.
- **Hex editor:** the WebAssembly template reads sections that claim to be up to 2^64 bytes long, and the BMP one a height of -2^31, without overflowing.

## 3.13.0

The terminal everywhere (on a server, on Windows), with the theme's colours, find and links; tables and links in Markdown; pull request comments in the editor.

- **Terminal colours from the theme:** the terminal takes its background, text, cursor, selection and 16 ANSI colours from the theme (a `"terminal"` section; the Theme Editor lists them). The 21 themes that come with PlumaCode have their authors' terminal colours, imported VS Code themes bring theirs, and the DOS theme is the prompt's light grey on black with the VGA colours.
- **Find in the terminal:** Cmd/Ctrl+F with the focus in a terminal finds in its scrollback and screen: every match marked, the newest first, Enter for older ones and Shift+Enter for newer, with Match Case and regular expressions.
- **Links in the terminal:** Cmd-click (Ctrl-click on Windows and Linux) a file name in a terminal to open it in the editor, at its line and column when they come with it (`src/main.cpp:12:5`, `main.cpp(12,5)`, Python's tracebacks), or a web address to open it in the browser. Holding the key underlines them.
- **Memory:** a git repository is let go, with what watches its files, once no window, side bar or blame uses it any more (before, every one opened stayed until PlumaCode quit).
- **Servers:** a file still being read from a server when its tab is closed is stopped there, not read to its end.
- **Terminal on a server:** in a folder opened over SSH, a terminal runs the shell on the server, over the same connection, starting in the folder. The folder's tasks are the server's too: Configure Tasks makes the file there and they run in terminals there.
- **Hex view:** a trackpad scrolls it smoothly, by pixels, as the editor and the large file view already did.
- **Links between Markdown documents:** Cmd/Ctrl-click a link to another document in the Markdown view to open it at the heading it names (`notes.md#set-up`), in its tab if it is already open. As on GitHub, `/docs/x.md` starts at the root of the repository, `notes` finds `notes.md` and a link to a folder opens its README. On a server, a link with a heading no longer fails to open.
- **Insert Table:** Edit → Insert Table, also in the command palette, starts a Markdown table where the caret is, in the preview (at its first cell) or in the source.
- **Large file view in the tab:** a document in the large file view has ▤ before its name in the tab (screen readers say "large file view").
- **Ctrl+Tab:** the order of use of the documents comes back with the session, and the recent files already closed are listed after the open ones, to open again.
- **Wrap every table:** the table menu's Wrap Text in All Tables (the setting `markdown.wrapTables`) wraps long text in the cells of all tables; a table can still say otherwise.
- **Whole rows and columns of a table:** click at the left of a row or at the top of a column to select it (Shift+click or drag for more). Copy gives the cells as tab-separated text, Delete and Cut empty them without touching the pipes, and the menu deletes the rows or columns together. Cut of a selection over several cells now keeps the pipes too.
- **Sort a table:** the table menu sorts the rows by a column, A to Z or Z to A, numbers by value and without case, empty cells last; one undo step.
- **Pull request comments in the editor:** when the branch checked out has an open pull request on GitHub, its comments on the code show in the margin beside their lines, where those lines are now (also after editing). A click shows the thread under the line, to reply, resolve it or go to the next. Git → Pull Request Comments does the same from the keyboard; the setting `gitPullRequestComments` turns it off.
- **Zoom in the terminal:** with the focus in a terminal, Zoom In, Zoom Out and Actual Size (Cmd/Ctrl + and −, Cmd/Ctrl+0) size the terminals' text, no longer the documents'.
- **Terminal on Windows:** the integrated terminal and the tasks now work on Windows (10 version 1809 or later), through a pseudo console: PowerShell 7 if it is installed, else Windows PowerShell, else `cmd.exe`, with the same panel, tabs, find, links and theme colours as on macOS and Linux, and the same keys (Alt+F12, Alt+Shift+F12, Ctrl+F5 for the last task).
- **F2 and Delete in the file tree:** with the window in front, F2 saved the document (Save has F2 too) instead of renaming the file chosen in the tree; the tree takes F2, Delete and Ctrl+Backspace (Cmd+Backspace on macOS) first now.
- **Memory and CPU with large files:** a file too large for change marks (`gutterDiffMaxSize`) is no longer kept a second time in memory to compare it with: a 50 MB JSON takes half the memory it did. Its fold levels are worked out in the background in a third of the time.
- **Memory with many files opened and closed:** on macOS each git command read the environment in a way whose objects waited to be freed; opening and closing tabs no longer makes PlumaCode grow.
- **Fewer git commands:** a file and its folder asking for the same repository at once ask git once, and the caret line's blame is worked out again only when HEAD moves (a commit, a checkout), not on every save or `git add`.
- **Settings on macOS:** PlumaCode → Settings… (Cmd+,) opened the project's tasks file instead of the settings: Qt took Terminal → Configure Tasks… for the Preferences item by its name.
- **Find in files:** a search could end without some of its results, the last files searched finishing after it said it was done.

## 3.12.0

Files in the tree: make, rename, move, copy, duplicate and delete them, and undo it.

- **Files in the tree:** right-click a file, a folder or the empty space below them for New File, New Folder, Rename (F2), Move to Trash (Delete), Copy Path, Copy Relative Path and Reveal in Finder. A renamed file that is open keeps its tab under the new name. On a server it deletes for good, after saying so.
- **Move and copy in the tree:** drag files and folders onto a folder to move them (with Option, or Ctrl on Windows and Linux, to copy), select several with Cmd/Ctrl or Shift, and Duplicate them. Files dropped from Finder or Explorer are copied in, also into a folder on a server. Nothing is ever replaced.
- **Undo in the tree:** Cmd/Ctrl+Z in the tree (or Undo in its right-click menu) takes back the last move, rename, duplicate, copy, new file or folder, and brings back what went to the Trash.
- **Tasks:** in the command palette, and Terminal → Run Last Task (Ctrl+F5, Command+F5 on macOS) runs the last one again.

## 3.11.0

Tasks: a project's commands, run by their keys in a terminal of their own.

- **Tasks:** a folder's commands in `.plumacode/tasks.jsonc` (Terminal → Configure Tasks… makes it), each run in a terminal of its own from Terminal → Run Task or by its keys (`"keys": "F5"`). Run again, a task runs in the same terminal, what is still running there stopped first; the terminal stays open with the output when the command ends, and the focus stays where it was. A task's keys win over the editor's own while its folder is open.

## 3.10.1

Moving the terminal from a right-click, and a terminal moved among the documents no longer hidden under the start screen.

- **Terminal:** right-click a terminal, or its tab in the panel or among the documents, to move it: to the panel at the bottom, left, right or top, or among the editor tabs.
- **Terminal:** Move to Editor Tabs in a new window, with the start screen showing, left the terminal hidden under it.

## 3.10.0

An integrated terminal, in a panel at any side of the window or among the documents, and smooth scrolling with a trackpad or a mouse wheel.

- **Integrated terminal** (Terminal menu, Alt+F12; on macOS also Control+`): your shell in a panel at the bottom, left, right or top of the window, or floating, with several terminals as its tabs; or among the documents as a tab of its own (Terminal → Move to Editor Tabs, and back). Moving it does not restart the shell. Colours (256 and true colour), full-screen programs (vim, htop, less), the mouse where the program asks for it, a scrollback of 5000 lines, selecting and copying with the mouse, and pasting (bracketed, as shells expect). It starts in the window's folder and uses the editor's font and theme. macOS and Linux; Windows to come.
- **Smooth scrolling:** the editor, the diffs and the large file view follow a trackpad pixel by pixel, momentum included, instead of jumping a line at a time, and a mouse wheel's notches glide over a few frames. The two columns of a side-by-side diff stay together to the pixel. `"smoothScrolling": false` scrolls by whole lines as before.

## 3.9.1

A Resource Monitor of PlumaCode's own CPU, memory, disk and open files; the lines each commit adds and removes; no more "Too many open files" with many repositories; and fixes for bugs, leaks and wasted work found in a review.

- **Resource Monitor** (View menu): what PlumaCode itself uses, as charts of the last five minutes: CPU (its own and that of the git and ssh it runs), memory, disk reads and writes, open files and threads, with the processes it runs. A field in the status bar shows the CPU and memory and opens it (`"resourceUsageInStatusBar": true`, or the box in the window). Nothing is measured while neither is shown.
- **"Too many open files":** PlumaCode started from the Dock could have only 256 files open, and a folder of many repositories ran several git commands for each at once, over 300 files open when they were read again; opening files and saving then failed. The limit is now what the system allows, and at most 8 git reads run at once in the whole program, which also keeps the computer less busy.
- **GitHub Actions:** while a pushed commit's runs are followed, the Actions list and the run shown are no longer asked for again every 10 seconds, only when a run or deployment changes.
- **Lines added and removed in a commit:** each file of a commit shows how many lines it adds and removes (+12 −3), the commit's header the total, and the diffs a + or − beside each changed line's number.
- **macOS:** the Help menu inside the window had About PlumaCode twice.
- **Fixes from a review for bugs, leaks and wasted work:**
  - **Git:** in a folder of several repositories, git no longer runs every 400 ms for as long as the window is open. With the System git backend the side bar's status no longer takes the index lock, which made it run again and again, and could make a commit typed in the terminal fail. Changing a setting no longer stops the branches of a folder's projects from updating. Switching branch no longer leaks.
  - **GitHub:**
    - A run that waits for hours (an environment waiting for approval) is asked about less often after 15 minutes and no longer followed after 3 hours.
    - **Re-run** and **Cancel Run** no longer stay disabled after choosing another run.
    - **Run Workflow** can no longer be sent twice, and keeps what was typed when the file is read again.
    - Running checks in the pull request list now update.
    - The cache of GitHub's answers is limited to 32 MB.
    - Two crashes are fixed: deleting a comment while the pull request reloaded, and a dialog left open while the remote changed.
  - **Servers and Markdown images:** an image link can no longer read `/dev/zero` until memory runs out, or block the server's agent with a FIFO. A file reported as huge no longer aborts. Saving over 1 GB on a server is refused with a message instead of dropping the connection. A git command on a server cancelled before it was sent no longer crashes.
  - **Large file view:** saving while JSON is formatted or minified now waits, because the file could get half of each and show as saved. Line numbers stay right after Save As to another file. Undo takes far less memory after many edits (each step kept a copy of the whole list of edited pieces), and scrolling no longer reads up to 2 MB again for each edited piece to count lines.
  - **Blame:** asking for two files' blame at once no longer leaves the first window loading.
  - **Servers:** many small replies arriving together are read in linear time (each one moved the rest of what had been read), and endless output from the shell's start-up files is no longer kept while connecting.

## 3.9.0

GitHub Actions in the repository window (runs, jobs, logs, re-running, running a workflow by hand, deployments), huge files and very long lines in the large file view, and undo that survives a restart.

- **Huge JSON files:** a JSON file of hundreds of MB is coloured only where it is shown, so jumping to its end or anywhere in it paints at once (it waited for the whole file before: 4.5 s for 100 MB); the folding of the rest comes in the background, without blocking.
- **Format JSON and Minify JSON** (Edit menu): a value on each line, indented as the document is, or the whitespace taken out, in the background with a Cancel button, undone in one step. Only whitespace moves. A minified JSON file (a single line of over 1 MB) offers to be formatted when it opens.
- **Large file view** (View menu, and offered for files too large for the memory or a minified JSON): edits text files of any size, larger than the memory too, reading them as they are shown. A file of 20 GB opens and jumps to its end at once using a few tens of MB, and typing takes about a millisecond anywhere, even in a single line of hundreds of MB (in the code editor a line of 50 MB took over half a second per key). Lines wrap, colours come from the language, lines are counted in the background for their numbers and Go to Line; Find, undo, saving a block at a time.
- **Files of several GB:** a file over 2 GB opens (Scintilla's positions were 32-bit) and saves (macOS refused one write of 2 GB or more). A text file that would take more than 60% of the memory asks first, and can open in the large file view or the hex editor instead; the hex editor saves a local file a block at a time (it read it all first). The copy of a huge unsaved document kept for recovery is written at most once a minute.
- **Very long lines go to the large file view:** a text file with a line of more than 256 KB (a minified JSON or JavaScript file) opens in the large file view, where typing in it takes a few ms, with a bar that offers **Format JSON** and **Open in the Code Editor**; minifying a JSON file shows the result there too. In the code editor a keystroke in such a line took about 0.45 s a MB, and after minifying 100 MB the window stopped answering for many seconds at a time. Undo goes back across: from the minified text to the formatted one in the code editor, and from a text formatted in the code editor to the large view it came from. Unsaved text with such a line, kept by the session or a crash recovery copy, comes back in the large file view too (it came back in the code editor, and the window stopped answering while opening).
- **JSON colours:** `true`, `false` and `null` are coloured, and so is what follows them on the line (it lost its colours: all of a minified file); escapes stay in their string, and links in strings look like links.
- **A folder with large files in git no longer keeps the computer busy:** the side bar's git marks hashed again, at every refresh, each tracked file whose times had changed (a disk image of 857 MB, in every repository of the folder), and refreshes asked for meanwhile ran at the same time, on every core. The status now keeps in the index what it found unchanged, as `git status` does, and one refresh runs at a time.
- **Editor | Large File in the status bar:** which view a text document is in, and a click (or Ctrl+K L) takes it to the other one, keeping the caret and the selection. Unsaved changes go across (the large file view refused documents with changes before) and undo comes back; a line too long for the code editor is asked about first.
- **Run Workflow…** in Actions: a workflow with a `workflow_dispatch` trigger runs by hand on the branch chosen, asking for the inputs its file declares there (text, yes/no, choice, number, environment), and the status bar follows the run.
- **Workflows and re-running as on the web:** Actions filters the runs by workflow; **Re-run Jobs** runs the failed jobs or all of them again (with debug logging if chosen), a job's context menu re-runs only that job, and earlier attempts of a run show their own jobs and logs.
- **Job logs, re-running and cancelling:** in Actions, a job's log shows under the jobs (a failed run opens at its first error, marked), and **Re-run Failed Jobs** and **Cancel Run** act on the run chosen; the status bar follows the run again.
- **Deployments and a notice when it is done:** following a merge or a push also follows where the commit is deployed (production, staging…: GitHub's deployments, with their address), in the status bar and under the run's jobs; when it all finishes while the window is not in front, the system notifies it.
- **GitHub Actions in the repository window:** **Actions** in the side bar lists the workflow runs (of every branch or of the current one) and, for the one chosen, its jobs and steps with how long each took, refreshing while they run. After merging a pull request or pushing, the status bar follows that commit's runs until they are done, and a click shows them.
- **Undo after restarting:** with hot exit, each tab's undo history is kept with the session and comes back with it, as in Sublime Text: undo goes on where it was left, through the saved state (not modified there), and across the code editor and the large file view (from a minified JSON back to the formatted one). A file that changed on disk meanwhile starts with no history, unless it has unsaved changes: those keep theirs and stay modified. The large file view's own edits are not kept.
- **About PlumaCode** (Help menu; on macOS also in the application menu): the version, with Qt's and the system's, and a button that copies them for a bug report.
- **Opening a file when the start screen shows:** a file opened from Finder or with `open -a` once the start screen showed (after quitting with every tab closed) loaded behind it, and nothing seemed to open.

## 3.8.0

Pull requests on GitHub inside the repository window, and folders that hold several projects, each with its own git repository.

- **A folder of projects, each with its own git repository:** opening a folder that holds several repositories (rather than being one) no longer says it has no git. PlumaCode finds them in its subfolders (`"gitRepositoryScanDepth"`, 3 levels by default), on servers and in WSL too. The status bar shows the current document's repository and branch (`⎇ api: main ●`) and switches its branches; Git ▸ Open Repository lists them all with their branch and changes; the side bar shows each project's branch beside its folder and marks the changed files of every one. **Repositories**, a view of the side bar, lists them all with their branch, changes and ↑/↓, with **Fetch All** and **Pull All**.
- **Pull requests on GitHub, in the repository window, as Tower:** when a remote is on GitHub, the side bar has **Pull Requests**: the list (those asking for your review and yours first, with their checks), and each one's description, conversation (comments, reviews, threads on the code, what happened), commits, files and checks. Comment (Markdown, with a preview), reply in the threads on the code, change or delete your comments, close and reopen. Open a pull request of a branch (pushed first if needed; develop or main as base following git-flow, title and description from its commits, reviewers, labels, draft). Review: comment on lines of the files, then approve or ask for changes; resolve threads. Merge (merge commit, squash or rebase, deleting the branch) and check one out. The GitHub account comes from the GitHub CLI or the token git already pushes with; otherwise a token pasted once, kept in git's credential helper. GitHub Enterprise too.

## 3.7.0

Folders inside WSL on Windows, as with VS Code's WSL extension: open a Linux distribution's folder and edit, search, use the terminal and Git there, or open it with `plumacode .` from a WSL terminal.

- **Folders in WSL (Windows):** **File ▸ Open Folder in WSL…** opens a folder of a Linux distribution of the Windows Subsystem for Linux, as VS Code's WSL extension: files, search, terminal and Git work inside the distribution, through the same agent as the folders over SSH, started with `wsl.exe` (no SSH server needed). A `\\wsl.localhost\Ubuntu\…` path opened from Windows goes there too, and `plumacode .` in a WSL terminal opens that folder (the installer can add it to the PATH).

## 3.6.0

Filters on the search results, one after another as `grep -v | grep -v`, and readable panels in the included VS Code themes (Monokai, One Dark Pro, Dracula… had black text on dark panels).

- **Filters on the search results, one after another, as `grep -v | grep -v`:** under Find in Files' Where, **Filter results** takes a text and leaves out the matches whose line has it (`"autocomplete", true`, as written); the next filter works on what is left. `+text` keeps only those lines, `path:components/autocomplete` looks at the files' paths, `/regex/` takes a regular expression. Each shows how many it left out, turns off with a click, goes with its × and is edited from its menu; a result's menu makes one at once from its line, file or folder. They stay for the next searches, and Replace All changes only what they leave.
- **Find in Files' counts in Spanish:** "3 matches in 2 files" was not translated.
- **Readable text in the included themes' panels:** with most of the VS Code themes (Monokai, One Dark Pro, Dracula…), the search view's counts and other texts on the panels were black on a dark background. A colour a theme's `"ui"` does not give now comes from its own editor colours, and a text colour always reads on its background, instead of the DOS theme's.

## 3.5.0

Requests from people who tried PlumaCode: thinner letters on macOS, spaces and tabs you can see, bracket pairs in colour, and twenty-one popular VS Code themes included; Find over the document and Search in the side bar with Replace, as in VS Code; every setting in the default settings; and the last tab closes too.

- **Thinner letters on macOS, as in VS Code:** text is no longer drawn with macOS's font smoothing, which made every letter look bolder than in other editors with the same font and size (about 13% more ink). `"fontSmoothing": true` brings it back; it applies when PlumaCode starts again.
- **See spaces and tabs:** View → Show Whitespace draws each space as a faint dot and each tab as a line, as in VS Code. `"renderWhitespace"` shows them by default: `"all"`, or `"leading"` for the indentation only. The colour is the theme's, from `editorWhitespace.foreground` for imported VS Code themes, or the text faded otherwise; the theme editor has it under Editor → Spaces and tabs.
- **Every setting in the default settings, and more of them:** the default settings list everything PlumaCode can be set to, and say where the rest lives (key bindings, themes, a folder's own settings); a test keeps it that way. New settings for how the editor looks, with VS Code's names: `"lineNumbers"`, `"renderLineHighlight"`, `"indentGuides"`, `"folding"`, `"matchBrackets"`, `"colorDecorators"`, `"scrollBeyondLastLine"`, `"rulers"` (`[80, 120]`), `"cursorStyle"` (`"line"`, `"block"`), `"cursorWidth"` and `"cursorBlinking"`.
- **Find in the document, over the document:** Find (Cmd/Ctrl+F) and Replace open over the top right corner of the document, as VS Code's find widget, instead of a bar under the editors next to Find in Files; with several groups it goes with the one you are in.
- **Search in the side bar, with Replace, as in VS Code:** Find in Files (Cmd/Ctrl+Shift+F) is now the side bar's Search view, beside Explorer, instead of a panel under the documents. It replaces too: Replace All (Cmd/Ctrl+Alt+Enter, after asking in the view), or one match or one file's from a result's menu, with `$1`… for a regular expression's groups. Open documents change in their editor (one undo step); other files on disk, keeping their line endings.
- **No more crash in the theme selector:** with the theme set to System and more than one window open, going through the themes in View → Select Theme… could make PlumaCode quit on macOS.
- **Bracket pairs in colour, as in VS Code:** `()`, `[]` and `{}` take a colour by how deep they are, so a bracket and its pair always share one and nested blocks are told apart; a bracket without a pair is red, and those in strings and comments do not count. On by default (`"bracketPairColorization"`); themes set the colours (`"brackets"` in their `"editor"` section, from `editorBracketHighlight.foreground1…6` for imported VS Code themes).
- **Popular themes included:** twenty-one well-known VS Code themes come with PlumaCode, ready in View → Select Theme… without downloading anything: One Dark Pro, Dracula, GitHub Dark and Light, Monokai, Tokyo Night (Storm, Light), Catppuccin Mocha and Latte, Night Owl (and Light), Nord, Gruvbox Dark and Light, Ayu Dark, Mirage and Light, Solarized Dark and Light, and Cobalt2. In the settings: `"theme": "dracula"` (the id or the name).
- **Imported VS Code themes, more faithful:** a theme whose `"type"` says dark but whose editor is light (Tokyo Night Light) is now taken as light, and the editor's colours with transparency (the current line, the selection) show as they would over the editor instead of opaque.
- **The last tab closes too, as in VS Code:** closing every tab leaves the window empty, with PlumaCode's logo faint in the middle, instead of an untitled document that could not be closed. Double-click there for a new document, or open a file; Close Tab (Cmd/Ctrl+W) in an empty window closes it.

## 3.4.0

A theme selector that previews every installed theme as you move through it; PlumaCode as the default application for the file types you choose, from a System Integration panel; VS Code themes imported straight from a `.vsix`; and tabs that close with their × again after a theme change.

- **Theme selector:** View → Select Theme… lists every theme there is: System, Light, Dark, DOS and those you imported or saved. Each one shows in every window as you move to it; Enter chooses it, Esc goes back to the one you had.
- **macOS application menu without repeats:** with more than one window open, Default Settings, System Integration… and Install 'plumacode' Command… showed once per window. Now they show once, and act on the window you are in.
- **Tabs close with their × again:** after changing the theme (from DOS to another, or back), the tabs that were already open had their × on the old side and a click on it did nothing. Now every tab has an ×, on the right side for the theme, drawn always (on macOS the system's own showed only under the mouse).
- **PlumaCode as the default application, from the app:** File → System Integration… (PlumaCode → System Integration… on macOS) lists the file types in groups; tick the ones PlumaCode should open when you double-click them, untick to give them back. On macOS, Windows (Windows itself asks when you had chosen another application there) and Linux.
- **The first start's Finder offer is in the window:** a bar at the top of the window instead of a dialog of its own, which could stay behind it. Finder's settings are in the System Integration panel.
- **VS Code themes, easier:** View → Import Theme… takes a VS Code extension as it is (`.vsix`), asking which of its themes, as well as a theme's `.json`; themes that build on another (`"include"`) or keep their colours in another file come out complete.

## 3.3.0

The blame of the caret's line in the status bar, as in VS Code; settings as in VS Code, with the defaults beside yours and a warning for settings left commented out; and a commit's files open in the editor with a double-click.

- **Blame in the status bar, as in VS Code:** who changed the caret's line last, when and in which commit, shown as soon as the caret moves; hover for the date and the commit's subject, click to see the commit. Lines not yet committed say so. On servers too. `"gitBlameStatusBar"` and `"gitBlameStatusBarTemplate"` (VS Code's variables) change it.
- **Settings as in VS Code:** Settings… opens your `settings.jsonc` with the default settings beside it, read-only, to copy from; a new `settings.jsonc` starts empty. A setting changed but left commented out (`// "theme": "dark",`) is pointed out when you save, with a button to remove the `//`.
- **Open a commit's files in the editor:** double-click a file in a commit's detail in the repository window to open it at its first change.

## 3.2.0

Git on servers: the repository window, blame, history and the change marks for folders opened over SSH, with the server's own git; folders and files opened from outside in a new window, as in VS Code; and Cmd/Ctrl+Shift+E to show the current file in the side bar.

- **Git on servers:** for a folder opened over SSH, Git → Open Repository, the branch in the status bar, File History, Blame and Line History work as with a local folder. The server's own git runs there through PlumaCode's helper, so fetch, pull and push use the server's keys or credential helper; discarding a new file deletes it on the server (Undo brings it back). The change marks in the margin and the letters in the side bar compare with git there too, as for local folders.
- **Folders and files in new windows, as in VS Code:** File → Open Folder, Connect to Server and the recent folders open in a new window unless the current one is empty. A file opened from Finder ("Open With"), Explorer, the Dock or the `plumacode` command opens in a new window unless it is open already or inside the folder of a window (files opened together share it).
- **Cmd/Ctrl+Shift+E shows the current file in the side bar, as in VS Code:** View → Reveal in Side Bar shows the side bar if hidden, opens the folders down to the file, selects it and puts the keys in the tree.

## 3.1.0

A git client in the style of Tower (branches, staging by hunks and lines, commits, fetch, pull and push, git-flow, history with its graph, conflicts, undo, blame); a hex editor for reverse engineering (disassembler, YARA rules, templates, binary comparison with insertions, conversions, patches, Intel HEX); an image preview for SVG and other images, switched with the code by Cmd/Ctrl+E; SVG in Markdown drawn as in a browser, light or dark; colour codes shown on their colour; a light or dark Markdown preview; and tabs that do not fit.

- **Image preview:** SVG, PNG, JPEG, GIF, WebP and other image files open as images, which fit the window, zoom (Cmd/Ctrl + wheel, a pinch, or the bar above), and show transparency on a checkerboard, light or dark backdrop. Cmd/Ctrl+E (View → Toggle Image Preview) switches to the SVG's code or the image's bytes and back; the preview shows unsaved edits. `"imagePreview": false` opens them as code or bytes.
- **Addresses and pointers in the hex editor:** a base address (Edit → Bytes → Addresses → Set Base Address…) shows addresses instead of offsets, and Go to takes them; Follow 16/32/64-bit Pointer goes where the value at the caret points, and Go Back and Go Forward return.
- **Bits and byte colours in the hex editor:** Edit → Bytes → Show → Bits shows each byte as its 8 bits, typed one at a time; Colour by Byte Kind colours zeros, printable ASCII, control characters and high bytes apart (`"hexBits"`, `"hexByteColours"`). Display options moved into that Show submenu.
- **Convert in the hex editor:** decompress or decode the selection as zlib, deflate, gzip, xz, LZMA, Base64 or hex digits, or compress or encode it, into a new document (Edit → Bytes → Convert).
- **Find XOR keys:** single-byte keys that give the most text, or repeating keys under which a known text appears, and apply one (Edit → Bytes → Find XOR Key…).
- **Files and patches:** insert a file at the caret, save the selection as a file, create IPS or BPS patches with the changes and apply them (Edit → Bytes → Files and Patches).
- **Intel HEX and S-record:** open them as the bytes they describe, at their base address, and export bytes as them (Edit → Bytes → Files and Patches).
- **Character tables and relative search:** `.tbl` tables for the hex editor's text column, and relative search for text in unknown encodings, which can make a table (Edit → Bytes).
- **More file structures:** GIF, JPEG, BMP, RIFF (WAV, AVI, WebP), MP4/MOV/HEIF, PDF, SQLite, gzip, tar, Java class, DEX and WebAssembly, besides PNG, ZIP, ELF, PE and Mach-O.
- **Bytes as an image:** the bytes drawn as grey, RGB, RGBA or 1-bit pixels in the side panel, in rows of any width; a click goes to the byte (Edit → Bytes → Show → Bytes as Image).
- **Binary comparison with insertions and deletions:** comparing two files in hex aligns them, so bytes inserted or deleted do not make the rest differ; Next/Previous Change go run by run, and the two scroll together through the alignment.
- **Disassembler in the hex editor:** x86 (16/32/64), ARM, Thumb, AArch64, MIPS, RISC-V and PowerPC with Capstone; executables (ELF, PE, Mach-O) give their architecture, addresses and entry point, and Go to Target follows jumps and calls (Edit → Bytes → Show → Disassemble).
- **YARA rules in the hex editor:** run YARA rules over the file or the selection, list the matches and bookmark them (Edit → Bytes → YARA Rules…). Text, hex and regex strings with their usual modifiers and conditions; not modules or loops.
- **Templates of your own in the hex editor:** describe a format in a `.hexstruct` file (structs, enums, bitfields, arrays sized by earlier fields, conditions, placement) and read files with it in the Structure tab, from your settings' `templates` folder, a folder's `.plumacode/templates`, or any file.
- **Changed bytes since saving:** the bytes typed or pasted are tinted until the file is saved, not until it is closed.
- **Colour codes on their colour:** `#RRGGBB`, `#RGB`, `#RRGGBBAA` and `#RGBA` codes are shown on the colour they name (blended with the background when they have alpha), with black or white text, in the code editor and in Markdown.
- **Light or dark Markdown preview:** a button at the top right of the preview (or View → Light or Dark Preview) shows it light or dark, whatever the theme.
- **Tabs that do not fit:** tab names are never cut short; the tabs that do not fit go to a list at the end of the bar, where they can be reordered or dragged back to the bar.
- **Reflog, file and line history, blame, submodules and worktrees:** the reflog in the repository window's side bar; a file's history across renames; blame in a window of its own; Git → File History, Blame and Who Changed This Line in the editor; submodules and worktrees in the side bar, each opened in its own window; Git → Recent Repositories.
- **Conflicts and Undo in the repository window:** a bar with Continue and Abort while a merge, rebase, cherry-pick or revert is half done; files resolved with mine or theirs; in the editor, conflicts tinted with buttons to keep mine, theirs or both. Undo (Cmd/Ctrl+Z) the last commit, amend, branch switch, branch deletion, staging, discarding or merge.
- **Diffs in two columns:** Two Columns in the repository window's diff shows the old version at the left and the new at the right, lines aligned and scrolling together, changed words marked.
- **Branches, tags, stashes and commits in the repository window:** from the context menus, merge, rebase, compare, create, rename, delete (locally and on the remote), publish and follow branches; create, push and delete tags; stash with a message and new files, apply, pop and delete stashes and see their changes; cherry-pick, revert and reset to a commit.
- **History in the repository window:** the commits with the graph of branches, branch and tag labels, author, date and hash, loaded page by page; this branch or all, searched by message, author, commit or file; a branch or tag's own history from the side bar. A commit's detail shows its message, parents, files and their diffs.
- **Git-flow in the repository window:** set it up, start and finish features, releases and hotfixes from the Git-flow button, whose menu follows the current branch. Releases and hotfixes propose the next version, are tagged and merged into both branches; features can be merged, rebased or squashed; finishes can push and stop on conflicts to continue later. Compatible with the `git flow` command's settings, with nothing to install.
- **Git, as Tower: Fetch, Pull and Push.** In the repository window's toolbar, with how many commits each moves, git's progress and Cancel. Pull merges or rebases (`"gitPullRebase"`) and can stash changes in the way; a new branch is published on its first push. When git asks for a user name, password or passphrase, PlumaCode asks in a dialog and keeps nothing. `"gitAutoFetch"` fetches in the background every N minutes.
- **Git, as Tower (second part): staging and committing.** Each changed file has a check box to stage or unstage it; each hunk has Stage, Unstage and Discard buttons, which act on the lines selected when there are some. Discard files from the list's menu (new files go to the trash). Write the commit below the list, amend the last one, and see what hooks say. An Activity panel shows every git command run and its output. Open in Git in the side bar's menu, and the window remembers its size and columns.
- **Git, as Tower (first part):** Git → Open Repository opens the folder's repository in a window of its own: branches, remotes, tags and stashes at the left; the changed files in the middle; the chosen file's diff at the right, with old and new line numbers, changed words marked and syntax colours. A double click checks out a branch, offering to stash changes in the way and bring them back. The editor's status bar shows the branch, and a click switches it.

### Fixes

- **SVG images in Markdown drawn black:** SVGs coloured with CSS custom properties (`var(--ink)`), light and dark styles, `rgba()` colours, `feDropShadow` or class rules on elements with their own stroke width came out as black shapes. They are now drawn as in a browser, light or dark with the preview; the image preview draws them the same way. Images changed on disk are shown again as they are now.
- **Spaces in table cells:** a space typed at the end of a cell's text stays there and shows, and the next letter goes after it. Before, typing "a b" in a cell gave "ab", and Backspace after a space deleted the letter before it.
- **Table headers cut short:** a column as wide as its text shows all of it, without an ellipsis.

## 3.0.0

The third major version: a hex editor, with a data inspector, byte tools, search with wildcards, binary comparison, bookmarks, entropy and strings, the structure of PNG, ZIP, ELF, PE and Mach-O files, and large binary files on servers read as you look at them. Also recent documents with Ctrl+Tab, a clock in the menu bar and scroll bars in the theme editor.

- **A hex editor:** binary files open in it, and **View → Hexadecimal** (Ctrl+K, H) shows any document there and back as text, keeping unsaved changes. Offsets, bytes in hex and as text; type digits or characters, over the bytes or inserting them (Insert); select, copy and paste as hex or text, undo; find bytes as hex or text, and go to an offset. Files of any size open at once. Opening a binary file no longer asks first.
- **Hex editor tools:** a data inspector beside the bytes (integers of 8 to 64 bits, float and double, a UTF-8 character, Unix dates, bits; little or big endian; type a value to write it). **Edit → Bytes**: fill the selection, insert bytes, XOR/AND/OR/add/subtract a pattern, reverse or swap the byte order, copy as hex, a C array, Python bytes, Base64 or an escaped string, and checksums (CRC-32, MD5, SHA-1, SHA-256, SHA-512).
- **Hex editor search and display:** find hex digits with wildcards (`4D ?? 90`) or a number of any of the inspector's types, list all the matches, and replace one or all of them (Find → Replace). Edit → Bytes groups the hex column by 1, 2, 4 or 8 bytes, shows the offsets in decimal, and shows the text column in ASCII, Latin-1, UTF-8 or EBCDIC.
- **Compare binary files:** Compare With… on a document in hex shows the other in hex beside it, scrolling together, with the bytes that differ tinted and Next/Previous Change going from one difference to the next.
- **Large files on servers in the hex editor:** a binary file over 64 MB on a server opens at once and only the parts you look at are read; editing, finding, saving or Read All read the rest. The agent has a new request to read part of a file.
- **File structure in the hex editor:** PNG, ZIP, ELF, PE and Mach-O files are read as their parts, in a tree beside the bytes, each part tinted on them; choosing one selects it, and what is wrong (a bad CRC, an offset outside the file) shows in red.
- **Hex analysis:** an entropy map of the whole file beside the bytes, byte statistics with a histogram, and the strings in the file (ASCII or UTF-16) listed beside the inspector. With a screen reader, moving the caret says the offset, the byte and its character.
- **Bookmarks in the hex editor:** mark ranges of bytes with a colour and a note (Edit → Bytes → Add Bookmark…), list them beside the inspector, go from one to the next; the session keeps them.
- **Recent documents, as in Atom:** Ctrl+Tab (Control+Tab on macOS) lists the window's documents by last use. Keep Ctrl down and press Tab to go down the list (Shift+Tab goes up), and let go to switch; a quick Ctrl+Tab goes back to the last one. Also **View → Recent Documents…**, where typing filters. The next and previous tab are still Ctrl+PgDown and Ctrl+PgUp (Command+Option+→ and ← on macOS).
- **A clock in the menu bar:** the date and time at the right of the window's menu bar, so they stay in view in full screen. They are written as the system's clock writes them, in its time zone; on macOS with the options of Control Centre → Clock (date, day of the week, 24-hour time, AM/PM, seconds). `"clockFormat"` sets a format of your own (Qt's date and time format), and `"menuBarItems": []` hides the clock.
- **Scroll bars in the theme editor:** their track, handle and width, apart from the window's colours (`ui.scrollBar`, `ui.scrollBarHandle`, `ui.scrollBarWidth`). Unset, they look as before.

## 2.0.1

Markdown tables you edit in their cells, and a clearer answer when an SSH server turns down a password.

- **Tables you edit in their cells:** a Markdown table stays a grid while the caret is in it. Type in the cells; Tab and Shift+Tab go from cell to cell (Tab in the last cell adds a row), Enter and Shift+Enter go down and up, the arrows cross cells, and Backspace or Delete never remove a pipe; a pipe you type or paste is escaped. A cell that does not fit ends in "…" and shows all its text in a tooltip.
- **Table options:** right-click a table, or click the **⋯** button beside it: wrap text in the cells (rows grow to show all of it), insert and delete rows and columns, align a column, fit the widths to the text, make the columns even or the table full width, tidy up the Markdown, delete the table, or edit tables as Markdown as before. Drag a column's right border to resize it; double-click it to fit the text again. Wrapping and widths are kept in an HTML comment above the table that other Markdown programs ignore. **Insert Table** is in the context menu outside tables.

### Fixes

- **SSH passwords:** when the server turns down a password, the question asked again now says so, instead of showing the same dialog without a word. A **Show** box shows what you typed. ([#86](https://github.com/SecureCMD/PlumaCode/issues/86))

## 2.0.0

The second major version: groups of tabs in a grid, independent windows, MS-DOS-style keys, changed lines in the margin and a theme editor.

- **Groups of tabs in a grid, as in VS Code:** split in any direction and nest the splits; the same document in two groups (one text and undo history, a caret each); drag a tab to another group or beside one; move the focus and files by group number or by side; enlarge, shrink, equal sizes and maximize; ready layouts. A group left without tabs closes. In the DOS look the current group is framed in white.
- **The window without key combinations, as in MS-DOS:** F10 (or Alt/Option alone) opens the menus, whose underlined letters work without Alt, and on macOS the menus are inside the window too; F6 goes zone by zone (side bar, groups, panel, status bar) and the zone with the focus is framed; Esc goes back to the document; F1 to F10 do the usual things (F2 Save, F5 the open documents, F7 Find, F8 Split, F9 Open…), shown in a line at the bottom with the DOS theme, as in Norton Commander. No two items of a menu share an underlined letter. A bar tells when a key binding of yours takes another's place or is one the system keeps.
- **Changed lines in the margin, as in VS Code:** added, modified and deleted lines, against the file's version in git (read by libgit2 inside PlumaCode, or by the system's git with `"git": "system"`) or, outside git, against the saved file; they follow typing, saving and `git add`. Alt+F5 and Alt+Shift+F5 go from change to change.
- **A theme editor:** View → Theme Editor… changes every colour and font of the theme while every window shows it; a colour picker with the 16 VGA colours; What Is This? finds what colours a place; saving writes a theme of your own with only the changes (from a built-in theme, named by the new `"base"`), or changes yours in place keeping its comments.
- **More for windows, themes and changes:** Window → Switch Window… and Next/Previous Window; a start screen with the recent folders and files in an empty window, and recent folders first in Open Recent; a folder's own settings in `.plumacode/settings.jsonc`; View → Compare With… puts another file beside, scrolling together; F1 lists the keys of the zone and of every command; the theme editor warns of low contrast (Fix Contrast), exports and imports themes; a click on a change mark shows the original lines with Revert, and the change marks show on the scroll bar too.
- **Independent windows:** each window is a folder or loose files. Files and folders from Finder, Explorer, the Dock or the `plumacode` command go to their window; File → Open in New Window and the side bar's context menu open in a new one. Closing a window with a folder keeps its state (and, with hot exit, its unsaved changes) with the folder, without asking, until the folder is opened again. After a crash each document comes back in its window. New Window and the recent folders in the Dock menu and the Windows Jump List.
- **Fixes:** comparing with the original now tints the changed lines, and works right after opening the file; the original keeps its name in the tab; the command palette and the quick panels open below the menus that macOS shows inside the window; long paths no longer hide the file names in the quick panels.

## 1.0.0-beta.1

The first beta of 1.0: a new look, the interface in Spanish, screen readers, and the last gaps before 1.0.

- **The DOS look, by default:** the editor in yellow on blue with the 16 colours of the VGA text mode, and the whole window to match: double-line frames, grey menus and dialogs, and a cyan status bar, as in MS-DOS EDIT. The Markdown preview keeps its modern look. Text is set in PC pixel fonts from the Ultimate Oldschool PC Font Pack (IBM VGA, EGA, MDA, BIOS, Toshiba and Amstrad, in Px437 and PxPlus), "Px437 IBM VGA 8x16" by default; they are drawn only at whole multiples of their size, so they stay sharp. `"theme": "system"` and an empty `"fontFamily"` bring back the previous look.
- **Spanish:** the whole interface, Qt's own dialogs, the Finder extension, the Windows installer and the Linux menu entry, following the system's language. The `"language"` setting (`"system"`, `"en"`, `"es"`) chooses it.
- **Screen readers:** the editor now tells screen readers its text, caret, selection and what you type, and every panel, list and button has a name. Not yet tried by hand with VoiceOver, NVDA or Orca: reports are welcome.
- **Markdown:**
  - "Preview" / "Source" in the status bar switches modes, and switching keeps the text in view.
  - `markdown.attachmentsFolder` sets where pasted and dropped images go.
  - Files over the preview limit offer "Show Preview Anyway".
  - Large documents take less memory.
- **Plain text folds by indentation**, as do languages PlumaCode does not colour.
- **Servers:**
  - Reconnect, Disconnect and Load Remote Images are in the menus and the command palette.
  - Remote images can be loaded "always", not just in one document.
  - The agent is tested on Debian 10 and RHEL 8, on Linux arm64, on macOS 11 or later, and on FreeBSD 14.4 and 15.1.
- **Linux:** the `.deb` depends on Qt's Wayland plugin, so PlumaCode runs on Wayland and not under XWayland.
- **macOS:** the Finder extension now watches only the startup disk; external disks keep their own icon in Finder's sidebar.
- **Windows:** a settings save that fails because another program has the file open for a moment is retried before it is reported.

## 0.4.1

- **Word wrap:** View > Word Wrap (Alt+Z, Option+Z on macOS) wraps long lines at the edge of the window instead of letting them go on to the right; the file does not change. It applies to every document of the window and the session remembers it. `"wordWrap": true` in the settings turns it on by default.

## 0.4.0

Folders on servers, over SSH.

- **File > Connect to Server…** opens a folder on any server you reach with `ssh`: a host of `~/.ssh/config` or `user@host[:port]`. Passwords, passphrases and new host keys are asked in PlumaCode's own dialogs.
- **A small agent** goes up to the server the first time (Linux, macOS and FreeBSD; x86_64 and arm64) and does the work there: no extra setup on the server, nothing to install by hand. It ships inside every package.
- **Remote files** open and save in the background, reload when they change on the server, and are never overwritten without asking when someone else changed them.
- **Goto Anything and Find in Files** work on the server's folder: the first results show up in a fraction of a second, even in folders of 50 000 files.
- **No lost work:** if the connection drops, PlumaCode reconnects by itself; saves wait for the connection and then go through.
- **Sessions, recent files and the command line** (`plumacode ssh://host/path`) know about servers; images and links in Markdown files on a server work too.

## 0.3.0

Packages for the three systems, built and published automatically.

- **Windows:** an installer (no administrator rights needed) and a portable `.zip`. PlumaCode appears in "Open with" for text and code files, and, optionally, "Open with PlumaCode" in the context menu of files, folders and the background of a folder.
- **Linux:** an AppImage that runs on X11 and Wayland, and a `.deb` for Debian 13 and Ubuntu 25.04 or later. PlumaCode appears in the application menu and in "Open with".
- **macOS:** the `.dmg` is now signed and notarized by the release workflow.
- **App icon** on every system.
- `-n` / `--new-window` on the command line.

## 0.2.0

macOS integration.

- **Finder extension:** "Open in PlumaCode" on files and folders, "New File…" on the background of a folder (asks for the name, numbers taken names, never overwrites; `.md` files open in the live preview) and a toolbar button. PlumaCode → Finder Integration… turns it on.
- **`plumacode` command:** installed from the PlumaCode menu; `plumacode file`, `plumacode .`, `-n`, `-w` (works as `core.editor`). One PlumaCode at a time: files go to the one that is running.
- **macOS window tabs** (Merge All Windows, the system's tab preference) and a Window menu.
- **Signed with Developer ID and notarized**, distributed as a `.dmg`.

## 0.1.0

First release: phases 0–4 of the roadmap.

- **Markdown live preview** (plumamd): CommonMark + GFM parser, incremental lazy layout, block elements, images, editing commands.
- **Editor:** Scintilla/Lexilla tabs, status bar, Sublime-style editing (multiple cursors, line commands), find and replace, go to line.
- **Files:** large files, encodings and line endings, changes on disk, crash recovery and hot exit, session and recent files.
- **Settings and themes:** JSONC settings, themes, fonts, zoom; commands, key bindings and command palette.
- **Folders and projects:** side bar, Goto Anything, Find in Files with `.gitignore` support, split view, several windows.
