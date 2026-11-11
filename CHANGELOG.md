# Changelog

The notes of each GitHub release come from its section here (`scripts/release-notes.sh`).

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
