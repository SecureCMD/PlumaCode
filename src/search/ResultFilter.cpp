// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "search/ResultFilter.h"

namespace plumacode {

std::optional<ResultFilter> ResultFilter::parse(const QString& input, QString* error) {
    QString s = input.trimmed();
    ResultFilter filter;
    if (s.startsWith(u'+')) {
        filter.keep = true;
        s.remove(0, 1);
    } else if (s.startsWith(u'-')) {
        s.remove(0, 1);
    }
    if (s.startsWith(QLatin1String("path:"))) {
        filter.onPath = true;
        s.remove(0, 5);
    }
    if (s.isEmpty()) return std::nullopt;
    // /regex/ or /regex/i
    const bool anyCase = s.size() > 3 && s.startsWith(u'/') && s.endsWith(QLatin1String("/i"));
    if (s.size() > 2 && s.startsWith(u'/') && (s.endsWith(u'/') || anyCase)) {
        const QString pattern = s.mid(1, s.size() - (anyCase ? 3 : 2));
        if (pattern.isEmpty()) return std::nullopt;
        QRegularExpression re(pattern, anyCase ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::NoPatternOption);
        if (!re.isValid()) {
            if (error) *error = re.errorString();
            return std::nullopt;
        }
        re.optimize();
        filter.regex = re;
        filter.text = s;
        return filter;
    }
    filter.text = s;
    return filter;
}

QString ResultFilter::written() const {
    QString s = keep ? QStringLiteral("+") : QString();
    if (onPath) s += QLatin1String("path:");
    // A text that would read as something else keeps its "-" (a leading "+" or "-", "path:").
    else if (!keep && !regex && (text.startsWith(u'+') || text.startsWith(u'-'))) s += u'-';
    return s + text;
}

bool ResultFilter::hits(const QString& line, const QString& path) const {
    const QString& in = onPath ? path : line;
    if (regex) return regex->match(in).hasMatch();
    if (!onPath) return in.contains(text);
    // A path's text starts a name: at the start or after a "/".
    for (qsizetype i = in.indexOf(text); i >= 0; i = in.indexOf(text, i + 1))
        if (i == 0 || in[i - 1] == u'/' || text.startsWith(u'/')) return true;
    return false;
}

int stageRemoving(const QList<ResultFilter>& filters, const QString& line, const QString& path) {
    for (int i = 0; i < filters.size(); ++i)
        if (!filters[i].passes(line, path)) return i;
    return -1;
}

}  // namespace plumacode
