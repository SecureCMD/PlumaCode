// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#pragma once

#include <sys/stat.h>

#include <atomic>
#include <cstdint>

#include "Output.h"

namespace agent {

// The requests that touch the file system, each answering through `out` until its last reply
// (Done, SearchDone or Error). They run on worker threads; `cancel` is set by a Cancel request.
using Reader = protocol::Reader;
void stat(Output& out, uint32_t id, Reader& in);
void listDirectory(Output& out, uint32_t id, Reader& in);
void listFiles(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel);
// Stops at a Cancel (QA-02: a tab closed while its file comes), with an Error "cancelled".
void readFile(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel);
void readRange(Output& out, uint32_t id, Reader& in);
void writeFile(Output& out, uint32_t id, Reader& in);
void createFile(Output& out, uint32_t id, Reader& in);
void removeFile(Output& out, uint32_t id, Reader& in);
// FT-01: the file tree's New Folder, Rename and Delete.
void makeFolder(Output& out, uint32_t id, Reader& in);
void rename(Output& out, uint32_t id, Reader& in);
void removeTree(Output& out, uint32_t id, Reader& in);
void copyTree(Output& out, uint32_t id, Reader& in);
void findInFiles(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel);
// GT-44 (RunGit.cpp): the server's git, its output sent as it comes.
void runGit(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel);

// TM-05 (Terminal.cpp): the user's shell on a pseudo-terminal, until it ends or is cancelled;
// typed into and resized by other requests naming it (answered by none), and asked about.
void openTerminal(Output& out, uint32_t id, Reader& in, const std::atomic<bool>& cancel);
// Made known at once (on the reading thread), so input sent right after OpenTerminal waits.
void reserveTerminal(uint32_t id);
void terminalInput(uint32_t terminal, std::string_view bytes);
void terminalResize(uint32_t terminal, uint32_t rows, uint32_t columns);
void terminalState(Output& out, uint32_t id, Reader& in);

protocol::FileStat statOf(const struct stat& st);

}  // namespace agent
