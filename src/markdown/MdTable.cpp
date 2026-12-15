// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MdTable.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace plumamd::table {

namespace {

bool blank(QStringView s) {
    return std::all_of(s.begin(), s.end(), [](QChar c) { return c == u' ' || c == u'\t'; });
}

QString number(double value) {
    return QString::number(std::round(value * 10) / 10, 'g', 4);
}

// The dashes of a delimiter cell with the colons of `align`.
QString delimiter(int dashes, Align align) {
    const bool left = align == Align::Left || align == Align::Center;
    const bool right = align == Align::Right || align == Align::Center;
    return (left ? QStringLiteral(":") : QString()) + QString(std::max(3, dashes), u'-') +
           (right ? QStringLiteral(":") : QString());
}

Align alignOf(QStringView cell) {
    const QStringView t = cell.trimmed();
    const bool left = t.startsWith(u':');
    const bool right = t.size() > 1 && t.endsWith(u':');
    return left && right ? Align::Center : left ? Align::Left : right ? Align::Right : Align::None;
}

}  // namespace

std::optional<Options> parseOptions(const QString& line) {
    static const QRegularExpression re(
        QStringLiteral("^(?:[ \\t]*>[ ]?)*[ \\t]*<!--\\s*plumacode:table(?:\\s+(.*?))?\\s*-->\\s*$"));
    const QRegularExpressionMatch m = re.match(line);
    if (!m.hasMatch()) return std::nullopt;
    Options options;
    for (const QString& word : m.captured(1).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        if (word == QLatin1String("wrap")) {
            options.wrap = true;
        } else if (word == QLatin1String("nowrap")) {
            options.noWrap = true;
        } else if (word.startsWith(QLatin1String("widths="))) {
            for (const QString& w : word.mid(7).split(u',')) {
                bool ok = false;
                const double value = w.toDouble(&ok);
                if (!ok || value <= 0 || value > 100) {
                    options.widths.clear();
                    break;
                }
                options.widths.append(value);
            }
        }
    }
    return options;
}

QString optionsLine(const Options& options, const QString& prefix) {
    QString line = prefix + QStringLiteral("<!-- plumacode:table");
    if (options.wrap) line += QStringLiteral(" wrap");
    else if (options.noWrap) line += QStringLiteral(" nowrap");
    if (!options.widths.isEmpty()) {
        QStringList widths;
        for (double w : options.widths) widths.append(number(w));
        line += QStringLiteral(" widths=") + widths.join(u',');
    }
    return line + QStringLiteral(" -->");
}

QString linePrefix(const QString& line) {
    static const QRegularExpression re(QStringLiteral("^(?:[ \\t]*>[ ]?)*[ \\t]*"));
    return re.match(line).captured(0);
}

Row Row::parse(const QString& line) {
    Row row;
    row.prefix = linePrefix(line);
    const QString rest = line.mid(row.prefix.size());
    QStringList pieces;
    QString piece;
    int pipes = 0;
    for (qsizetype i = 0; i < rest.size(); ++i) {
        if (rest[i] == u'\\' && i + 1 < rest.size()) {
            piece += rest[i];
            piece += rest[++i];
        } else if (rest[i] == u'|') {
            pieces.append(piece);
            piece.clear();
            ++pipes;
        } else {
            piece += rest[i];
        }
    }
    pieces.append(piece);
    if (pipes > 0 && pieces.first().isEmpty()) {
        row.leading = true;
        pieces.removeFirst();
        --pipes;
    }
    if (pipes > 0 && blank(pieces.last())) {
        row.trailing = true;
        row.suffix = pieces.takeLast();
    }
    row.cells = pieces;
    return row;
}

QString Row::text() const {
    QString line = prefix;
    if (leading) line += u'|';
    line += cells.join(u'|');
    if (trailing) line += u'|' + suffix;
    return line;
}

QString insertColumn(const QString& line, int column, bool separator) {
    Row row = Row::parse(line);
    const QString empty = separator ? QStringLiteral(" --- ") : QStringLiteral("  ");
    while (row.cells.size() < column) row.cells.append(empty);
    row.cells.insert(column, empty);
    // A blank last cell is not a cell without a pipe after it.
    if (column == row.cells.size() - 1) row.trailing = true;
    return row.text();
}

QString removeColumn(const QString& line, int column) {
    Row row = Row::parse(line);
    if (column < 0 || column >= row.cells.size() || row.cells.size() < 2) return line;
    row.cells.removeAt(column);
    if (!row.leading && !row.trailing && row.cells.size() == 1) row.trailing = true;  // still a table row
    return row.text();
}

QString setAlignment(const QString& separatorLine, int column, Align align) {
    Row row = Row::parse(separatorLine);
    if (column < 0) return separatorLine;
    while (row.cells.size() <= column) row.cells.append(QStringLiteral(" --- "));
    if (column == row.cells.size() - 1) row.trailing = true;
    const QString cell = row.cells[column];
    const QString trimmed = cell.trimmed();
    if (trimmed.isEmpty()) {
        row.cells[column] = u' ' + delimiter(3, align) + u' ';
        return row.text();
    }
    const qsizetype lead = cell.indexOf(trimmed);
    row.cells[column] = cell.left(lead) + delimiter(int(trimmed.count(u'-')), align) + cell.mid(lead + trimmed.size());
    return row.text();
}

QString padRow(const QString& line, int columns) {
    Row row = Row::parse(line);
    if (row.cells.size() >= columns) return line;
    while (row.cells.size() < columns) row.cells.append(QStringLiteral("  "));
    row.trailing = true;
    return row.text();
}

QStringList newTable(int columns, int rows, const QString& prefix, const std::function<QString(int)>& name) {
    QStringList header;
    QStringList separator;
    QStringList body;
    for (int c = 0; c < columns; ++c) {
        header.append(u' ' + name(c + 1) + u' ');
        separator.append(QStringLiteral(" --- "));
        body.append(QStringLiteral("  "));
    }
    QStringList lines{prefix + u'|' + header.join(u'|') + u'|', prefix + u'|' + separator.join(u'|') + u'|'};
    for (int r = 0; r < rows; ++r) lines.append(prefix + u'|' + body.join(u'|') + u'|');
    return lines;
}

QString emptyRow(const QString& header, int columns) {
    Row row;
    row.prefix = Row::parse(header).prefix;
    row.leading = true;
    row.trailing = true;
    for (int c = 0; c < columns; ++c) row.cells.append(QStringLiteral("  "));
    return row.text();
}

QStringList tidy(const QStringList& lines) {
    if (lines.size() < 2) return lines;
    QList<Row> rows;
    for (const QString& line : lines) rows.append(Row::parse(line));
    const int columns = int(rows.at(0).cells.size());
    QList<Align> aligns;
    for (int c = 0; c < columns; ++c) aligns.append(c < rows.at(1).cells.size() ? alignOf(rows.at(1).cells.at(c)) : Align::None);
    QList<int> widths(columns, 3);
    for (qsizetype r = 0; r < rows.size(); ++r) {
        if (r == 1) continue;
        for (int c = 0; c < columns && c < rows.at(r).cells.size(); ++c)
            widths[c] = std::max(widths[c], int(rows.at(r).cells.at(c).trimmed().size()));
    }
    QStringList out;
    for (qsizetype r = 0; r < rows.size(); ++r) {
        Row row = rows.at(r);
        QStringList cells;
        for (int c = 0; c < std::max<int>(columns, int(row.cells.size())); ++c) {
            const QString text = c < row.cells.size() ? row.cells.at(c).trimmed() : QString();
            if (c >= columns) {
                cells.append(u' ' + text + u' ');
            } else if (r == 1) {
                const int edges = (aligns[c] == Align::Left || aligns[c] == Align::Right) ? 1
                                  : aligns[c] == Align::Center                            ? 2
                                                                                          : 0;
                cells.append(u' ' + delimiter(widths[c] - edges, aligns[c]) + u' ');
            } else {
                const int pad = widths[c] - int(text.size());
                QString padded = text;
                if (aligns[c] == Align::Right) padded = QString(pad, u' ') + text;
                else if (aligns[c] == Align::Center) padded = QString(pad / 2, u' ') + text + QString(pad - pad / 2, u' ');
                else padded = text + QString(pad, u' ');
                cells.append(u' ' + padded + u' ');
            }
        }
        row.cells = cells;
        row.leading = true;
        row.trailing = true;
        row.suffix.clear();
        out.append(row.text());
    }
    return out;
}

int typedSpacesEnd(const QString& line, int end) {
    int stop = end;
    while (stop < line.size() && line.at(stop) == u' ') ++stop;
    if (stop < line.size() && stop > end) --stop;  // a pipe follows: one space stays padding
    return stop;
}

QString cellText(const QString& text) {
    QString flat = text;
    flat.replace(QStringLiteral("\r\n"), QStringLiteral(" "));
    flat.replace(u'\n', u' ');
    flat.replace(u'\r', u' ');
    flat.replace(QChar::ParagraphSeparator, u' ');
    flat.replace(QChar::LineSeparator, u' ');
    QString out;
    int backslashes = 0;
    for (QChar c : flat) {
        if (c == u'|' && backslashes % 2 == 0) out += u'\\';
        backslashes = c == u'\\' ? backslashes + 1 : 0;
        out += c;
    }
    return out;
}

}  // namespace plumamd::table
