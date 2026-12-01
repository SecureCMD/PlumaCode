// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MdOutline.h"

#include "markdown/MdParser.h"

#include <algorithm>

namespace plumamd {

namespace {

// YAML front matter ("---" … "---" at the top) blanked out, line breaks kept, so that its
// closing fence is not read as a setext heading underline (the editor's own parser knows
// about front matter; the whole-document parse does not).
QString withoutFrontMatter(QStringView markdown) {
    if (!markdown.startsWith(u"---")) return markdown.toString();
    const QList<QStringView> lines = markdown.split(u'\n');
    if (lines.first().trimmed() != u"---") return markdown.toString();
    for (qsizetype i = 1; i < std::min<qsizetype>(lines.size(), 1000); ++i) {
        const QStringView t = lines[i].trimmed();
        if ((t == u"---" && lines[i].startsWith(u'-')) || (t == u"..." && lines[i].startsWith(u'.'))) {
            QString out = QString(int(i + 1), u'\n');
            for (qsizetype j = i + 1; j < lines.size(); ++j) {
                out += lines[j];
                if (j + 1 < lines.size()) out += u'\n';
            }
            return out;
        }
    }
    return markdown.toString();
}

}  // namespace

QList<OutlineHeading> outline(QStringView markdown) {
    const Tree tree = parse(withoutFrontMatter(markdown));
    QList<OutlineHeading> headings;
    for (const Node& node : tree.nodes) {
        if (node.type != NodeType::Heading) continue;
        QString text = tree.source.mid(node.contentBegin, node.contentEnd - node.contentBegin).simplified();
        headings.append({node.level, node.firstLine, text});
    }
    std::sort(headings.begin(), headings.end(), [](const OutlineHeading& a, const OutlineHeading& b) { return a.line < b.line; });
    return headings;
}

QString linkAt(QStringView markdown, int offset) {
    const Tree tree = parse(withoutFrontMatter(markdown));
    // The innermost link around the offset (a link cannot contain another one, but an image
    // inside a link can).
    QString url;
    for (const Node& node : tree.nodes)
        if (node.type == NodeType::Link && node.begin <= offset && offset < node.end) url = node.url;
    return url;
}

}  // namespace plumamd
