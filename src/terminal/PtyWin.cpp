// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// TW-01: the pseudo-terminal on Windows: a pseudo console (ConPTY, Windows 10 1809 and later).
// The program gets a console whose screen Windows turns into the same VT sequences a Unix
// terminal reads; what is typed goes in through a pipe, what it shows comes out through
// another. ReadFile on that pipe blocks: a thread of its own reads it and hands each piece to
// the GUI thread. Its functions are looked up at run time, so that PlumaCode still starts on a
// Windows without them (the terminal says it cannot start).

#include "terminal/Pty.h"

#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QStandardPaths>
#include <QWinEventNotifier>

#include <algorithm>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX  // min and max are std's
#endif
#include <windows.h>
#include <tlhelp32.h>

namespace plumacode {

namespace {

using CreatePseudoConsoleFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, HPCON*);
using ResizePseudoConsoleFn = HRESULT(WINAPI*)(HPCON, COORD);
using ClosePseudoConsoleFn = void(WINAPI*)(HPCON);

struct ConsoleFunctions {
    CreatePseudoConsoleFn create = nullptr;
    ResizePseudoConsoleFn resize = nullptr;
    ClosePseudoConsoleFn close = nullptr;
};

const ConsoleFunctions& consoleFunctions() {
    static const ConsoleFunctions functions = [] {
        ConsoleFunctions f;
        if (HMODULE kernel = ::GetModuleHandleW(L"kernel32.dll")) {
            f.create = reinterpret_cast<CreatePseudoConsoleFn>(::GetProcAddress(kernel, "CreatePseudoConsole"));
            f.resize = reinterpret_cast<ResizePseudoConsoleFn>(::GetProcAddress(kernel, "ResizePseudoConsole"));
            f.close = reinterpret_cast<ClosePseudoConsoleFn>(::GetProcAddress(kernel, "ClosePseudoConsole"));
        }
        return f;
    }();
    return functions;
}

COORD sizeOf(int rows, int columns) {
    return COORD{SHORT(std::clamp(columns, 1, 32767)), SHORT(std::clamp(rows, 1, 32767))};
}

QString systemError(DWORD code) {
    wchar_t* text = nullptr;
    ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                     reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    const QString message = text ? QString::fromWCharArray(text).trimmed() : QStringLiteral("error %1").arg(code);
    if (text) ::LocalFree(text);
    return message;
}

// One argument as CommandLineToArgvW (and the C runtime) reads it back.
QString quoted(const QString& argument) {
    if (!argument.isEmpty() && !argument.contains(u' ') && !argument.contains(u'\t') && !argument.contains(u'"'))
        return argument;
    QString out = QStringLiteral("\"");
    int backslashes = 0;
    for (const QChar c : argument) {
        if (c == u'\\') {
            ++backslashes;
            continue;
        }
        if (c == u'"') out += QString(backslashes * 2 + 1, u'\\');
        else out += QString(backslashes, u'\\');
        out += c;
        backslashes = 0;
    }
    out += QString(backslashes * 2, u'\\');
    out += u'"';
    return out;
}

// The processes `parent` started that still run (not the console host itself).
QList<std::pair<DWORD, QString>> childrenOf(DWORD parent) {
    QList<std::pair<DWORD, QString>> children;
    HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return children;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = ::Process32FirstW(snapshot, &entry); more; more = ::Process32NextW(snapshot, &entry)) {
        if (entry.th32ParentProcessID != parent || entry.th32ProcessID == parent) continue;
        const QString name = QString::fromWCharArray(entry.szExeFile);
        if (name.compare(QStringLiteral("conhost.exe"), Qt::CaseInsensitive) == 0) continue;
        children.append({entry.th32ProcessID, name});
    }
    ::CloseHandle(snapshot);
    return children;
}

QString programName(const QString& exe) {
    const QString name = QFileInfo(exe).fileName();
    return name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive) ? name.chopped(4) : name;
}

}  // namespace

struct Pty::Console {
    HPCON console = nullptr;
    HANDLE input = INVALID_HANDLE_VALUE;   // ours: what the program reads
    HANDLE output = INVALID_HANDLE_VALUE;  // ours: what the program shows
    HANDLE process = nullptr;
    QString program;
    std::thread reader;
    QWinEventNotifier* exited = nullptr;

    void closeConsole() {
        if (console) {
            // Hangs the program up (CTRL_CLOSE_EVENT) and, once the console host is gone, ends
            // the output pipe: the reader sees its end.
            consoleFunctions().close(console);
            console = nullptr;
        }
    }
};

Pty::Pty(QObject* parent) : PtyBase(parent) {}

Pty::~Pty() {
    if (!console_) return;
    Console& c = *console_;
    if (c.exited) c.exited->setEnabled(false);
    c.closeConsole();
    if (c.process && !finished_ && ::WaitForSingleObject(c.process, 100) == WAIT_TIMEOUT) ::TerminateProcess(c.process, 1);
    if (c.input != INVALID_HANDLE_VALUE) ::CloseHandle(c.input);
    if (c.reader.joinable()) {
        // Without the console the pipe ends; if a program it started still holds it, stop the read.
        if (::WaitForSingleObject(c.reader.native_handle(), 500) == WAIT_TIMEOUT) ::CancelSynchronousIo(c.reader.native_handle());
        c.reader.join();
    }
    if (c.output != INVALID_HANDLE_VALUE) ::CloseHandle(c.output);
    if (c.process) ::CloseHandle(c.process);
}

QString Pty::userShell() {
    for (const QString& name : {QStringLiteral("pwsh.exe"), QStringLiteral("powershell.exe")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty()) return QDir::toNativeSeparators(found);
    }
    wchar_t system[MAX_PATH] = {};
    if (const UINT n = ::GetSystemDirectoryW(system, MAX_PATH); n > 0 && n < MAX_PATH) {
        const QString powershell = QString::fromWCharArray(system) + QStringLiteral("\\WindowsPowerShell\\v1.0\\powershell.exe");
        if (QFileInfo::exists(powershell)) return powershell;
    }
    const QString comspec = qEnvironmentVariable("COMSPEC");
    if (!comspec.isEmpty() && QFileInfo::exists(comspec)) return comspec;
    return QString::fromWCharArray(system) + QStringLiteral("\\cmd.exe");
}

QStringList Pty::shellArguments(const QString& shell) {
    const QString name = programName(shell).toLower();
    if (name == u"pwsh" || name == u"powershell") return {QStringLiteral("-NoLogo")};
    return {};
}

bool Pty::start(const QString& program, const QStringList& arguments, const QString& directory,
                const QStringList& environment, int rows, int columns, QString* error) {
    auto fail = [error](const QString& what) {
        if (error) *error = what;
        return false;
    };
    if (console_) return fail(QStringLiteral("already started"));
    const ConsoleFunctions& functions = consoleFunctions();
    if (!functions.create || !functions.resize || !functions.close)
        return fail(QStringLiteral("this version of Windows has no pseudo console (Windows 10 1809 or later)"));
    const QFileInfo info(program);
    if (!info.isAbsolute() || !info.isFile()) return fail(QStringLiteral("%1: not a program").arg(program));

    auto console = std::make_unique<Console>();
    HANDLE inputRead = INVALID_HANDLE_VALUE;
    HANDLE outputWrite = INVALID_HANDLE_VALUE;
    if (!::CreatePipe(&inputRead, &console->input, nullptr, 0)) return fail(systemError(::GetLastError()));
    if (!::CreatePipe(&console->output, &outputWrite, nullptr, 0)) {
        const DWORD code = ::GetLastError();
        ::CloseHandle(inputRead);
        ::CloseHandle(console->input);
        return fail(systemError(code));
    }
    const HRESULT created = functions.create(sizeOf(rows, columns), inputRead, outputWrite, 0, &console->console);
    // The console host has its own handles to these ends now.
    ::CloseHandle(inputRead);
    ::CloseHandle(outputWrite);
    if (FAILED(created)) {
        ::CloseHandle(console->input);
        ::CloseHandle(console->output);
        return fail(systemError(DWORD(created)));
    }
    auto undo = [&console] {
        console->closeConsole();
        ::CloseHandle(console->input);
        ::CloseHandle(console->output);
    };

    SIZE_T attributesSize = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attributesSize);
    std::vector<char> attributes(attributesSize);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!::InitializeProcThreadAttributeList(list, 1, 0, &attributesSize) ||
        !::UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console->console, sizeof(HPCON), nullptr, nullptr)) {
        const DWORD code = ::GetLastError();
        undo();
        return fail(systemError(code));
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    // The console's own handles, never this program's (its standard handles may be pipes).
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.lpAttributeList = list;

    QString commandLine = quoted(QDir::toNativeSeparators(program));
    for (const QString& a : arguments) commandLine += u' ' + quoted(a);
    std::wstring command = commandLine.toStdWString();
    // "NAME=value\0NAME=value\0\0"
    QString block;
    for (const QString& e : environment) block += e + QChar(u'\0');
    block += QChar(u'\0');
    std::wstring env = block.toStdWString();
    const std::wstring dir = QDir::toNativeSeparators(directory.isEmpty() ? QDir::homePath() : directory).toStdWString();

    PROCESS_INFORMATION process{};
    const BOOL started = ::CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                                          EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, env.data(), dir.c_str(),
                                          &startup.StartupInfo, &process);
    const DWORD startError = ::GetLastError();
    ::DeleteProcThreadAttributeList(list);
    if (!started) {
        undo();
        return fail(QStringLiteral("%1: %2").arg(program, systemError(startError)));
    }
    ::CloseHandle(process.hThread);
    console->process = process.hProcess;
    console->program = program;
    pid_ = qint64(process.dwProcessId);

    // What the program shows, read on a thread of its own (ReadFile on the pipe blocks).
    const HANDLE pipe = console->output;
    console->reader = std::thread([this, pipe] {
        std::vector<char> buffer(64 * 1024);
        for (;;) {
            DWORD n = 0;
            if (!::ReadFile(pipe, buffer.data(), DWORD(buffer.size()), &n, nullptr) || n == 0) break;
            QMetaObject::invokeMethod(this, [this, bytes = QByteArray(buffer.data(), qsizetype(n))] { emit output(bytes); },
                                      Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(this, [this] { readerEnded(); }, Qt::QueuedConnection);
    });
    console->exited = new QWinEventNotifier(console->process, this);
    connect(console->exited, &QWinEventNotifier::activated, this, &Pty::processEnded);
    console_ = std::move(console);
    return true;
}

void Pty::processEnded() {
    if (!console_ || processEnded_) return;
    console_->exited->setEnabled(false);
    DWORD code = 0;
    exitCode_ = ::GetExitCodeProcess(console_->process, &code) ? int(code) : -1;
    processEnded_ = true;
    // What it showed last is still in the console host: closing the console sends it and then
    // ends the pipe, and the terminal ends when the reader has it all.
    console_->closeConsole();
    if (readerEnded_) readerEnded();
}

void Pty::readerEnded() {
    readerEnded_ = true;
    if (!processEnded_ || finished_) return;
    finished_ = true;
    emit finished(exitCode_);
}

void Pty::write(const QByteArray& bytes) {
    if (!console_ || finished_ || processEnded_ || bytes.isEmpty()) return;
    // The console host reads all the time: what is typed goes at once.
    qsizetype done = 0;
    while (done < bytes.size()) {
        DWORD n = 0;
        if (!::WriteFile(console_->input, bytes.constData() + done, DWORD(bytes.size() - done), &n, nullptr)) return;
        done += qsizetype(n);
    }
}

void Pty::resize(int rows, int columns) {
    if (!console_ || !console_->console) return;
    consoleFunctions().resize(console_->console, sizeOf(rows, columns));
}

bool Pty::othersInFront() const {
    if (!console_ || finished_ || processEnded_) return false;
    return !childrenOf(DWORD(pid_)).isEmpty();
}

QString Pty::foregroundProgram() const {
    if (!console_ || finished_ || processEnded_) return {};
    const auto children = childrenOf(DWORD(pid_));
    return programName(children.isEmpty() ? console_->program : children.last().second);
}

QString Pty::currentDirectory() const {
    // Another process's folder is not something Windows tells: the terminal's start folder then.
    return {};
}

}  // namespace plumacode
