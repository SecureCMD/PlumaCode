# PlumaCode

A fast, minimal, open source code editor for macOS, Windows and Linux, inspired by Sublime Text,
with an Obsidian-style live-preview Markdown editor, written natively in C++.

> **Status:** early development (phase 0). Not usable yet.

## Goals

- **Fast:** instant startup, low memory usage, smooth typing in very large files.
- **Simple:** works well out of the box; no plugins, no mandatory configuration.
- **Native:** C++20 and Qt 6. No Electron, no web views, no JavaScript.
- **Markdown live preview:** edit Markdown directly on the rendered document, switch to
  source with one keystroke. The file is never reformatted.
- **OS integration:** "Open with", Finder toolbar button and context menu on macOS, Explorer
  context menu on Windows, `.desktop` integration on Linux.

## Building

Requirements:
- CMake 3.24 or later
- Ninja
- A C++20 compiler (Clang 15+, GCC 12+ or MSVC 2022)
- Qt 6.8 or later, with the `Core5Compat` module

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release
```

If CMake cannot find Qt, pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<platform>`.

Scintilla and Lexilla are downloaded automatically at configure time from their official
release tarballs, and verified by SHA-256.

## License

PlumaCode is released under the [MIT License](LICENSE).
Third-party components and their licenses are listed in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
