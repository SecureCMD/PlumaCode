// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD

#include "markdown/MdLineParser.h"

#include <QRegularExpression>

namespace plumamd {
namespace {

void mark(LineInfo& info, qsizetype start, qsizetype length, quint8 role) {
    for (qsizetype i = start; i < start + length && i < info.roles.size(); ++i) {
        info.roles[i] |= role;
    }
}

// Marks delimiters as markers and the content between them with `role`.
void markDelimited(LineInfo& info, const QString& text, const QRegularExpression& re,
                   quint8 role) {
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        // Group 1: opening delimiter, 2: content, 3: closing delimiter.
        mark(info, m.capturedStart(1), m.capturedLength(1), RoleMarker);
        mark(info, m.capturedStart(2), m.capturedLength(2), role);
        mark(info, m.capturedStart(3), m.capturedLength(3), RoleMarker);
    }
}

void parseInline(LineInfo& info, const QString& text) {
    static const QRegularExpression code(QStringLiteral("(`)([^`]+)(`)"));
    static const QRegularExpression bold(QStringLiteral("(\\*\\*)(.+?)(\\*\\*)"));
    static const QRegularExpression italic(
        QStringLiteral("(?<![*\\w])(\\*)(?!\\*)(.+?)(?<!\\*)(\\*)(?![*\\w])"));
    static const QRegularExpression strike(QStringLiteral("(~~)(.+?)(~~)"));
    static const QRegularExpression link(QStringLiteral("(\\[)([^\\]]+)(\\]\\([^)]*\\))"));

    markDelimited(info, text, code, RoleCode);
    markDelimited(info, text, bold, RoleBold);
    markDelimited(info, text, italic, RoleItalic);
    markDelimited(info, text, strike, RoleStrike);
    markDelimited(info, text, link, RoleLink);
}

}  // namespace

LineInfo parseLine(const QString& text, bool inFence) {
    static const QRegularExpression fence(QStringLiteral("^\\s*```"));
    static const QRegularExpression heading(QStringLiteral("^(#{1,6})\\s"));
    static const QRegularExpression quote(QStringLiteral("^>\\s?"));
    static const QRegularExpression task(QStringLiteral("^(\\s*[-*+]\\s)\\[([ xX])\\]\\s"));
    static const QRegularExpression list(QStringLiteral("^\\s*([-*+]|\\d+[.)])\\s"));
    static const QRegularExpression rule(QStringLiteral("^\\s*([-*_])(\\s*\\1){2,}\\s*$"));
    static const QRegularExpression image(QStringLiteral("^!\\[([^\\]]*)\\]\\(([^)\\s]+)\\)\\s*$"));
    static const QRegularExpression tableSep(
        QStringLiteral("^\\s*\\|?\\s*:?-{3,}:?\\s*(\\|\\s*:?-{3,}:?\\s*)+\\|?\\s*$"));
    static const QRegularExpression tableRow(QStringLiteral("^\\s*\\|.*\\|\\s*$"));

    LineInfo info;
    info.roles.fill(RoleText, text.size());

    if (fence.match(text).hasMatch()) {
        info.kind = LineKind::FenceMarker;
        mark(info, 0, text.size(), RoleMarker);
        return info;
    }
    if (inFence) {
        info.kind = LineKind::Code;
        return info;
    }
    if (text.trimmed().isEmpty()) {
        info.kind = LineKind::Blank;
        return info;
    }
    if (const auto m = image.match(text); m.hasMatch()) {
        info.kind = LineKind::Image;
        info.imageAlt = m.captured(1);
        info.imagePath = m.captured(2);
        mark(info, 0, text.size(), RoleMarker);
        return info;
    }
    if (tableSep.match(text).hasMatch()) {
        info.kind = LineKind::TableSeparator;
        return info;
    }
    if (tableRow.match(text).hasMatch()) {
        info.kind = LineKind::TableRow;
        parseInline(info, text);
        return info;
    }
    if (rule.match(text).hasMatch()) {
        info.kind = LineKind::Rule;
        mark(info, 0, text.size(), RoleMarker);
        return info;
    }
    if (const auto m = heading.match(text); m.hasMatch()) {
        info.kind = LineKind::Heading;
        info.headingLevel = static_cast<int>(m.capturedLength(1));
        mark(info, 0, m.capturedLength(0), RoleMarker);
    } else if (const auto m = quote.match(text); m.hasMatch()) {
        info.kind = LineKind::Quote;
        mark(info, 0, m.capturedLength(0), RoleMarker);
    } else if (const auto m = task.match(text); m.hasMatch()) {
        info.kind = LineKind::Task;
        info.taskChecked = m.captured(2) != QLatin1String(" ");
        info.taskBoxStart = static_cast<int>(m.capturedStart(2)) - 1;
        // "- [ ] " is replaced by a drawn checkbox outside the active block.
        mark(info, 0, m.capturedLength(0), RoleMarker);
    } else if (list.match(text).hasMatch()) {
        info.kind = LineKind::ListItem;
    } else {
        info.kind = LineKind::Paragraph;
    }
    parseInline(info, text);
    return info;
}

QStringList tableCells(const QString& row) {
    QString t = row.trimmed();
    if (t.startsWith(QLatin1Char('|'))) t.remove(0, 1);
    if (t.endsWith(QLatin1Char('|'))) t.chop(1);
    QStringList cells = t.split(QLatin1Char('|'));
    for (QString& c : cells) c = c.trimmed();
    return cells;
}

}  // namespace plumamd
