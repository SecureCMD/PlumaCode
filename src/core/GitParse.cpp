// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "core/GitParse.h"

#include <QHash>

namespace plumacode::gitparse {

namespace {

QString text(QByteArrayView bytes) { return QString::fromUtf8(bytes); }

// The fields of `record` split at its first `count - 1` spaces: the last one keeps the rest
// (a path, which can hold spaces).
QList<QByteArrayView> fields(QByteArrayView record, int count) {
    QList<QByteArrayView> out;
    while (out.size() < count - 1) {
        const qsizetype space = record.indexOf(' ');
        if (space < 0) break;
        out.append(record.first(space));
        record = record.sliced(space + 1);
    }
    out.append(record);
    return out;
}

// The records of `out`, ended (or separated) by `separator`.
QList<QByteArrayView> records(QByteArrayView out, char separator) {
    QList<QByteArrayView> list;
    qsizetype from = 0;
    while (from < out.size()) {
        qsizetype end = out.indexOf(separator, from);
        if (end < 0) end = out.size();
        list.append(out.sliced(from, end - from));
        from = end + 1;
    }
    return list;
}

int number(QByteArrayView bytes, int fallback = 0) {
    bool ok = false;
    const int n = bytes.toInt(&ok);
    return ok ? n : fallback;
}

}  // namespace

char FileChange::letter() const {
    if (conflicted) return 'C';
    if (untracked) return 'U';
    for (char c : {staged, unstaged})
        if (c == 'R' || c == 'C') return 'R';
    if (staged == 'A') return 'A';
    if (staged == 'D' || unstaged == 'D') return 'D';
    return 'M';
}

std::optional<Status> parseStatus(QByteArrayView out) {
    Status status;
    const QList<QByteArrayView> list = records(out, '\0');
    for (qsizetype i = 0; i < list.size(); ++i) {
        const QByteArrayView record = list[i];
        if (record.isEmpty()) continue;
        if (record.startsWith("# ")) {
            const QList<QByteArrayView> f = fields(record.sliced(2), 2);
            if (f.size() < 2) continue;
            if (f[0] == "branch.oid") {
                status.oid = f[1] == "(initial)" ? QString() : text(f[1]);
            } else if (f[0] == "branch.head") {
                status.branch = f[1] == "(detached)" ? QString() : text(f[1]);
            } else if (f[0] == "branch.upstream") {
                status.upstream = text(f[1]);
            } else if (f[0] == "branch.ab") {
                const QList<QByteArrayView> ab = fields(f[1], 2);
                if (ab.size() == 2) {
                    status.ahead = number(ab[0].sliced(1));
                    status.behind = number(ab[1].sliced(1));
                }
            }
            continue;
        }
        FileChange change;
        const char kind = record[0];
        if (kind == '?' && record.size() > 2) {
            change.path = text(record.sliced(2));
            change.untracked = true;
        } else if (kind == '!') {
            continue;  // ignored files, if asked for
        } else if (kind == '1' || kind == '2' || kind == 'u') {
            const int count = kind == '1' ? 9 : kind == '2' ? 10 : 11;
            const QList<QByteArrayView> f = fields(record, count);
            if (f.size() != count || f[1].size() != 2) return std::nullopt;
            change.staged = f[1][0];
            change.unstaged = f[1][1];
            change.submodule = f[2].startsWith('S');
            change.path = text(f[count - 1]);
            if (kind == '2') {
                change.similarity = number(f[8].sliced(1));
                if (i + 1 < list.size()) change.originalPath = text(list[++i]);
            } else if (kind == 'u') {
                change.conflicted = true;
            }
        } else {
            return std::nullopt;
        }
        status.files.append(change);
    }
    return status;
}

// Fields separated by NUL (%00), refs by newlines: a subject has no newline.
const char* const kRefsFormat =
    "%(refname)%00%(objectname)%00%(*objectname)%00%(HEAD)%00%(upstream:short)%00"
    "%(upstream:track,nobracket)%00%(committerdate:unix)%00%(*committerdate:unix)%00%(subject)";

QList<Ref> parseRefs(QByteArrayView out) {
    QList<Ref> refs;
    for (QByteArrayView line : records(out, '\n')) {
        const QList<QByteArrayView> f = records(line, '\0');
        if (f.size() < 9) continue;
        Ref ref;
        ref.fullName = text(f[0]);
        if (ref.fullName.startsWith(u"refs/heads/")) {
            ref.kind = Ref::Kind::Local;
            ref.name = ref.fullName.sliced(11);
        } else if (ref.fullName.startsWith(u"refs/remotes/")) {
            ref.kind = Ref::Kind::Remote;
            ref.name = ref.fullName.sliced(13);
            if (ref.name.endsWith(u"/HEAD")) continue;  // the remote's default branch: a pointer
            ref.remote = ref.name.section(u'/', 0, 0);
        } else if (ref.fullName.startsWith(u"refs/tags/")) {
            ref.kind = Ref::Kind::Tag;
            ref.name = ref.fullName.sliced(10);
        } else {
            continue;
        }
        // An annotated tag: the commit it points to and that commit's date.
        ref.oid = text(f[2].isEmpty() ? f[1] : f[2]);
        ref.head = f[3] == "*";
        ref.upstream = text(f[4]);
        for (QByteArrayView part : records(f[5], ',')) {
            part = part.trimmed();
            if (part == "gone") ref.upstreamGone = true;
            else if (part.startsWith("ahead ")) ref.ahead = number(part.sliced(6));
            else if (part.startsWith("behind ")) ref.behind = number(part.sliced(7));
        }
        ref.date = (f[7].isEmpty() ? f[6] : f[7]).toLongLong();
        ref.subject = text(f[8]);
        refs.append(ref);
    }
    return refs;
}

const char* const kStashFormat = "%gd%x1f%ct%x1f%gs";

QList<Stash> parseStashes(QByteArrayView out) {
    QList<Stash> stashes;
    for (QByteArrayView record : records(out, '\0')) {
        record = record.trimmed();
        const QList<QByteArrayView> f = records(record, '\x1f');
        if (f.size() < 3 || !f[0].startsWith("stash@{")) continue;
        Stash stash;
        stash.index = number(f[0].sliced(7).chopped(1), -1);
        if (stash.index < 0) continue;
        stash.date = f[1].toLongLong();
        stash.message = text(f[2]);
        stashes.append(stash);
    }
    return stashes;
}

QString unquotePath(QByteArrayView path) {
    if (path.size() < 2 || !path.startsWith('"') || !path.endsWith('"')) return text(path);
    QByteArray bytes;
    path = path.sliced(1, path.size() - 2);
    for (qsizetype i = 0; i < path.size(); ++i) {
        const char c = path[i];
        if (c != '\\' || i + 1 >= path.size()) {
            bytes.append(c);
            continue;
        }
        const char e = path[++i];
        switch (e) {
        case 'a': bytes.append('\a'); break;
        case 'b': bytes.append('\b'); break;
        case 'f': bytes.append('\f'); break;
        case 'n': bytes.append('\n'); break;
        case 'r': bytes.append('\r'); break;
        case 't': bytes.append('\t'); break;
        case 'v': bytes.append('\v'); break;
        default:
            if (e >= '0' && e <= '7' && i + 2 < path.size()) {
                bytes.append(char(((e - '0') << 6) | ((path[i + 1] - '0') << 3) | (path[i + 2] - '0')));
                i += 2;
            } else {
                bytes.append(e);  // \" and \\.
            }
        }
    }
    return QString::fromUtf8(bytes);
}

namespace {

// A path in a "---"/"+++" line, or after "rename from": without git's "a/" or "b/" and the tab
// git adds when the name has spaces. Empty for /dev/null.
QString diffPath(QByteArrayView path, bool prefixed) {
    if (path.endsWith('\t')) path.chop(1);
    if (path == "/dev/null") return {};
    QString unquoted = unquotePath(path);
    if (prefixed && unquoted.size() > 2 && unquoted[1] == u'/') unquoted = unquoted.sliced(2);
    return unquoted;
}

// The paths of "diff --git a/x b/y" when no other line says them (binary or mode changes): the
// same path twice, or two quoted ones.
void gitLinePaths(QByteArrayView rest, FileDiff& file) {
    if (rest.startsWith('"')) {
        const qsizetype end = rest.indexOf("\" ", 1);
        if (end > 0) {
            file.oldPath = diffPath(rest.first(end + 1), true);
            file.newPath = diffPath(rest.sliced(end + 2), true);
        }
        return;
    }
    const qsizetype length = (rest.size() - 5) / 2;
    if (length > 0 && rest.sliced(2, length) == rest.sliced(5 + length)) {
        file.oldPath = file.newPath = text(rest.sliced(2, length));
        return;
    }
    const qsizetype split = rest.indexOf(" b/");
    if (split > 0) {
        file.oldPath = text(rest.sliced(2, split - 2));
        file.newPath = text(rest.sliced(split + 3));
    }
}

// "-12,5" or "+3" (the count is 1 when left out).
void range(QByteArrayView part, int& start, int& count) {
    part = part.sliced(1);
    const qsizetype comma = part.indexOf(',');
    if (comma < 0) {
        start = number(part);
        count = 1;
    } else {
        start = number(part.first(comma));
        count = number(part.sliced(comma + 1));
    }
}

}  // namespace

int FileDiff::addedLines() const {
    int n = 0;
    for (const Hunk& h : hunks)
        for (const DiffLine& l : h.lines) n += l.kind == DiffLine::Kind::Added;
    return n;
}

int FileDiff::removedLines() const {
    int n = 0;
    for (const Hunk& h : hunks)
        for (const DiffLine& l : h.lines) n += l.kind == DiffLine::Kind::Removed;
    return n;
}

QList<FileDiff> parseDiff(QByteArrayView out) {
    QList<FileDiff> files;
    FileDiff* file = nullptr;
    Hunk* hunk = nullptr;
    int oldLeft = 0;
    int newLeft = 0;
    int oldLine = 0;
    int newLine = 0;
    bool pathsFromLines = false;
    bool gone = false;  // after "new file mode": no old path; after "deleted file mode": no new
    bool born = false;
    for (QByteArrayView line : records(out, '\n')) {
        if (hunk && (oldLeft > 0 || newLeft > 0)) {
            const char c = line.isEmpty() ? ' ' : line[0];
            DiffLine d;
            d.text = line.isEmpty() ? QByteArray() : line.sliced(1).toByteArray();
            if (c == ' ' && oldLeft > 0 && newLeft > 0) {
                d.kind = DiffLine::Kind::Context;
                d.oldLine = oldLine++;
                d.newLine = newLine++;
                --oldLeft;
                --newLeft;
            } else if (c == '-' && oldLeft > 0) {
                d.kind = DiffLine::Kind::Removed;
                d.oldLine = oldLine++;
                --oldLeft;
            } else if (c == '+' && newLeft > 0) {
                d.kind = DiffLine::Kind::Added;
                d.newLine = newLine++;
                --newLeft;
            } else if (c == '\\') {
                if (!hunk->lines.isEmpty()) hunk->lines.last().noNewline = true;
                continue;
            } else {
                hunk = nullptr;  // malformed: a hunk shorter than its header said
                goto header;
            }
            hunk->lines.append(d);
            continue;
        }
        if (line.startsWith('\\')) {
            if (hunk && !hunk->lines.isEmpty()) hunk->lines.last().noNewline = true;
            continue;
        }
    header:
        if (line.startsWith("diff --git ") || line.startsWith("diff --cc ") || line.startsWith("diff --combined ")) {
            files.append(FileDiff());
            file = &files.last();
            hunk = nullptr;
            pathsFromLines = false;
            gone = born = false;
            if (line.startsWith("diff --git ")) gitLinePaths(line.sliced(11), *file);
            else file->oldPath = file->newPath = diffPath(line.sliced(line.indexOf(' ', 5) + 1), false);
            continue;
        }
        if (!file) continue;
        if (line.startsWith("@@ ")) {
            const qsizetype end = line.indexOf(" @@", 3);
            if (end < 0) continue;
            const QList<QByteArrayView> parts = fields(line.sliced(3, end - 3), 2);
            if (parts.size() != 2 || !parts[0].startsWith('-') || !parts[1].startsWith('+')) continue;
            file->hunks.append(Hunk());
            hunk = &file->hunks.last();
            range(parts[0], hunk->oldStart, hunk->oldCount);
            range(parts[1], hunk->newStart, hunk->newCount);
            hunk->section = line.sliced(end + 3).trimmed().toByteArray();
            oldLeft = hunk->oldCount;
            newLeft = hunk->newCount;
            oldLine = hunk->oldStart;
            newLine = hunk->newStart;
        } else if (line.startsWith("--- ")) {
            file->oldPath = diffPath(line.sliced(4), true);
            pathsFromLines = true;
        } else if (line.startsWith("+++ ")) {
            file->newPath = diffPath(line.sliced(4), true);
            pathsFromLines = true;
        } else if (line.startsWith("new file mode ")) {
            file->newMode = text(line.sliced(14));
            born = true;
        } else if (line.startsWith("deleted file mode ")) {
            file->oldMode = text(line.sliced(18));
            gone = true;
        } else if (line.startsWith("old mode ")) {
            file->oldMode = text(line.sliced(9));
        } else if (line.startsWith("new mode ")) {
            file->newMode = text(line.sliced(9));
        } else if (line.startsWith("similarity index ")) {
            file->similarity = number(line.sliced(17).chopped(1));
        } else if (line.startsWith("rename from ") || line.startsWith("copy from ")) {
            file->oldPath = diffPath(line.sliced(line.indexOf(" from ") + 6), false);
            (line[0] == 'r' ? file->renamed : file->copied) = true;
        } else if (line.startsWith("rename to ") || line.startsWith("copy to ")) {
            file->newPath = diffPath(line.sliced(line.indexOf(" to ") + 4), false);
        } else if (line.startsWith("Binary files ") || line == "GIT binary patch") {
            file->binary = true;
            if (line.startsWith("Binary files ") && !pathsFromLines) {
                // "Binary files a/x and /dev/null differ"
                QByteArrayView rest = line.sliced(13);
                if (rest.endsWith(" differ")) rest.chop(7);
                const qsizetype and_ = rest.indexOf(" and ");
                if (and_ > 0) {
                    if (rest.first(and_) == "/dev/null") gone = false, born = true;
                    if (rest.sliced(and_ + 5) == "/dev/null") gone = true;
                }
            }
        } else {
            continue;
        }
        if (born && !pathsFromLines) file->oldPath.clear();
        if (gone && !pathsFromLines) file->newPath.clear();
    }
    return files;
}

QByteArray quotePath(const QString& path) {
    const QByteArray bytes = path.toUtf8();
    bool quote = false;
    for (char c : bytes)
        if (c == '"' || c == '\\' || (static_cast<unsigned char>(c) < 0x20) || c == 0x7f) quote = true;
    if (!quote) return bytes;
    QByteArray out("\"");
    for (char c : bytes) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
                out += '\\' + QByteArray::number(static_cast<unsigned char>(c), 8).rightJustified(3, '0');
            else out += c;
        }
    }
    return out + '"';
}

QByteArray buildPatch(const FileDiff& file, const QList<PatchPart>& parts, bool reverse) {
    QByteArray body;
    int delta = 0;  // how many lines the hunks before moved the next one's other side
    int oldTotal = 0;
    int newTotal = 0;
    for (const PatchPart& part : parts) {
        if (part.hunk < 0 || part.hunk >= file.hunks.size()) continue;
        const Hunk& h = file.hunks[part.hunk];
        QByteArray lines;
        int oldCount = 0;
        int newCount = 0;
        bool changes = false;
        for (qsizetype i = 0; i < h.lines.size(); ++i) {
            const DiffLine& l = h.lines[i];
            const bool chosen = part.lines.isEmpty() || part.lines.contains(int(i));
            char mark = ' ';
            if (l.kind == DiffLine::Kind::Added) {
                // Not chosen: forward, it is not added; reverse, it is there and stays.
                if (!chosen && !reverse) continue;
                mark = chosen ? '+' : ' ';
            } else if (l.kind == DiffLine::Kind::Removed) {
                // Not chosen: forward, it is there and stays; reverse, it is gone and stays so.
                if (!chosen && reverse) continue;
                mark = chosen ? '-' : ' ';
            }
            changes = changes || mark != ' ';
            if (mark != '+') ++oldCount;
            if (mark != '-') ++newCount;
            lines += mark;
            lines += l.text;
            lines += '\n';
            if (l.noNewline) lines += "\\ No newline at end of file\n";
        }
        if (!changes) continue;
        // The side the patch applies to keeps its numbers; the other moves by what the hunks
        // before changed. A range of 0 lines starts at the line before it.
        int oldStart = h.oldStart;
        int newStart = h.newStart;
        if (!reverse) {
            const int first = (h.oldCount == 0 ? h.oldStart + 1 : h.oldStart) + delta;
            newStart = newCount == 0 ? first - 1 : first;
            delta += newCount - oldCount;
        } else {
            const int first = (h.newCount == 0 ? h.newStart + 1 : h.newStart) - delta;
            oldStart = oldCount == 0 ? first - 1 : first;
            delta += newCount - oldCount;
        }
        oldTotal += oldCount;
        newTotal += newCount;
        body += "@@ -" + QByteArray::number(oldStart) + ',' + QByteArray::number(oldCount) + " +" + QByteArray::number(newStart) + ','
              + QByteArray::number(newCount) + " @@\n" + lines;
    }
    if (body.isEmpty()) return {};
    // A side is /dev/null only while it stays empty: part of a new file staged is still a new
    // file in the index, but unstaging part of one leaves the file there.
    const bool created = file.added() && oldTotal == 0;
    const bool deleted = file.deleted() && newTotal == 0;
    const QString path = file.path();
    const QByteArray a = quotePath(QStringLiteral("a/") + path);
    const QByteArray b = quotePath(QStringLiteral("b/") + path);
    QByteArray patch = "diff --git " + a + ' ' + b + '\n';
    if (created) patch += "new file mode " + (file.newMode.isEmpty() ? QByteArray("100644") : file.newMode.toLatin1()) + '\n';
    if (deleted) patch += "deleted file mode " + (file.oldMode.isEmpty() ? QByteArray("100644") : file.oldMode.toLatin1()) + '\n';
    patch += "--- " + (created ? QByteArray("/dev/null") : a) + '\n';
    patch += "+++ " + (deleted ? QByteArray("/dev/null") : b) + '\n';
    return patch + body;
}

QList<BlameLine> parseBlame(QByteArrayView out) {
    // Each line: "<oid> <original> <final> [<group size>]", the commit's headers the first time
    // it shows up, then "\t<text>".
    struct Info {
        QString author;
        QString email;
        qint64 date = 0;
        QString summary;
        QString filename;
    };
    QHash<QString, Info> commits;
    QList<BlameLine> lines;
    BlameLine current;
    bool inLine = false;
    for (QByteArrayView l : records(out, '\n')) {
        if (!inLine) {
            const QList<QByteArrayView> f = fields(l, 4);
            if (f.size() < 3 || f[0].size() < 40) continue;
            current = BlameLine();
            current.oid = QString::fromLatin1(f[0]);
            current.originalLine = number(f[1]);
            current.line = number(f[2]);
            inLine = true;
            continue;
        }
        Info& info = commits[current.oid];
        if (l.startsWith('\t')) {
            current.text = l.sliced(1).toByteArray();
            current.author = info.author;
            current.authorEmail = info.email;
            current.date = info.date;
            current.summary = info.summary;
            current.originalPath = info.filename;
            lines.append(current);
            inLine = false;
        } else if (l.startsWith("author ")) {
            info.author = QString::fromUtf8(l.sliced(7));
        } else if (l.startsWith("author-mail ")) {
            QByteArrayView mail = l.sliced(12);
            if (mail.startsWith('<') && mail.endsWith('>')) mail = mail.sliced(1, mail.size() - 2);
            info.email = QString::fromUtf8(mail);
        } else if (l.startsWith("author-time ")) {
            info.date = l.sliced(12).toLongLong();
        } else if (l.startsWith("summary ")) {
            info.summary = QString::fromUtf8(l.sliced(8));
        } else if (l.startsWith("filename ")) {
            info.filename = unquotePath(l.sliced(9));
        }
    }
    return lines;
}

QList<Submodule> parseSubmodules(QByteArrayView out) {
    QList<Submodule> list;
    for (QByteArrayView l : records(out, '\n')) {
        if (l.size() < 42) continue;
        Submodule m;
        m.state = l[0];
        const QByteArrayView rest = l.sliced(1);
        const qsizetype space = rest.indexOf(' ');
        if (space < 0) continue;
        m.oid = QString::fromLatin1(rest.first(space));
        QByteArrayView path = rest.sliced(space + 1);
        // "path (describe)"
        if (path.endsWith(')')) {
            const qsizetype open = path.lastIndexOf(" (");
            if (open > 0) {
                m.describe = QString::fromUtf8(path.sliced(open + 1));
                path = path.first(open);
            }
        }
        m.path = unquotePath(path);
        list.append(m);
    }
    return list;
}

QList<Worktree> parseWorktrees(QByteArrayView out) {
    QList<Worktree> list;
    Worktree w;
    bool any = false;
    auto flush = [&] {
        if (any && !w.path.isEmpty()) list.append(w);
        w = Worktree();
        any = false;
    };
    for (QByteArrayView l : records(out, '\n')) {
        if (l.isEmpty()) {
            flush();
            continue;
        }
        any = true;
        if (l.startsWith("worktree ")) w.path = QString::fromUtf8(l.sliced(9));
        else if (l.startsWith("HEAD ")) w.oid = QString::fromLatin1(l.sliced(5));
        else if (l.startsWith("branch ")) {
            w.branch = QString::fromUtf8(l.sliced(7));
            if (w.branch.startsWith(QLatin1String("refs/heads/"))) w.branch = w.branch.sliced(11);
        } else if (l == "bare") w.bare = true;
        else if (l.startsWith("locked")) w.locked = true;
    }
    flush();
    return list;
}

}  // namespace plumacode::gitparse
