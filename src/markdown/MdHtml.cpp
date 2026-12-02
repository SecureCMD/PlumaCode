// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MdHtml.h"

#include <QRegularExpression>

#include "markdown/MdText.h"

namespace plumamd {

namespace {

using text::escapeHtml;

class HtmlRenderer {
public:
    HtmlRenderer(const Tree& tree, const HtmlOptions& options) : tree_(tree), options_(options) {}

    QString render() {
        Walker walker(tree_, tree_.root());
        int node;
        bool entering;
        while (walker.next(node, entering)) visit(node, entering);
        return out_;
    }

private:
    void lit(QStringView s) { out_.append(s); }
    void cr() {
        if (!out_.isEmpty() && !out_.endsWith(u'\n')) out_.append(u'\n');
    }
    void tag(QStringView name) {
        if (disableTags_ > 0) return;
        out_.append(u'<');
        out_.append(name);
        out_.append(u'>');
    }
    void text(QStringView s) { escapeHtml(out_, s); }
    void raw(const QString& html) { out_.append(options_.tagFilter ? filterTags(html) : html); }

    static QString filterTags(const QString& html) {
        static const QRegularExpression re(
            QStringLiteral("<(?=/?(?:title|textarea|style|xmp|iframe|noembed|noframes|script|plaintext)(?:[ \\t\\n\\r\\f>]|/>))"),
            QRegularExpression::CaseInsensitiveOption);
        QString out = html;
        out.replace(re, QStringLiteral("&lt;"));
        return out;
    }

    bool inTightList(int paragraph) const {
        const int item = tree_[paragraph].parent;
        if (item < 0 || tree_[item].type != NodeType::Item) return false;
        const int list = tree_[item].parent;
        return list >= 0 && tree_[list].tight;
    }

    void taskCheckbox(int paragraph) {
        const int item = tree_[paragraph].parent;
        if (item < 0 || tree_[item].type != NodeType::Item || !tree_[item].task || tree_[item].firstChild != paragraph)
            return;
        lit(tree_[item].checked ? u"<input checked=\"\" disabled=\"\" type=\"checkbox\"> "
                                : u"<input disabled=\"\" type=\"checkbox\"> ");
    }

    static QString alignAttr(Align a) {
        switch (a) {
        case Align::Left: return QStringLiteral(" align=\"left\"");
        case Align::Center: return QStringLiteral(" align=\"center\"");
        case Align::Right: return QStringLiteral(" align=\"right\"");
        default: return {};
        }
    }

    void visit(int index, bool entering) {
        const Node& n = tree_[index];
        switch (n.type) {
        case NodeType::Document: break;
        case NodeType::BlockQuote:
            cr();
            lit(entering ? u"<blockquote>" : u"</blockquote>");
            cr();
            break;
        case NodeType::List: {
            const QString name = n.ordered ? QStringLiteral("ol") : QStringLiteral("ul");
            cr();
            if (entering) {
                if (n.ordered && n.level != 1)
                    lit(QStringLiteral("<ol start=\"%1\">").arg(n.level));
                else
                    tag(name);
            } else {
                tag(u'/' + name);
            }
            cr();
            break;
        }
        case NodeType::Item:
            if (entering) {
                lit(u"<li>");
            } else {
                lit(u"</li>");
                cr();
            }
            break;
        case NodeType::Paragraph:
            if (inTightList(index)) {
                if (entering) taskCheckbox(index);
                break;
            }
            if (entering) {
                cr();
                lit(u"<p>");
                taskCheckbox(index);
            } else {
                lit(u"</p>");
                cr();
            }
            break;
        case NodeType::Heading:
            if (entering) {
                cr();
                lit(QStringLiteral("<h%1>").arg(n.level));
            } else {
                lit(QStringLiteral("</h%1>").arg(n.level));
                cr();
            }
            break;
        case NodeType::CodeBlock: {
            cr();
            const QString lang = n.info.section(QRegularExpression(QStringLiteral("[ \\t\\n]+")), 0, 0,
                                                QString::SectionSkipEmpty);
            if (!lang.isEmpty()) {
                QString attr;
                escapeHtml(attr, lang);
                lit(QStringLiteral("<pre><code class=\"language-%1\">").arg(attr));
            } else {
                lit(u"<pre><code>");
            }
            text(n.literal);
            lit(u"</code></pre>");
            cr();
            break;
        }
        case NodeType::HtmlBlock:
            cr();
            raw(n.literal);
            cr();
            break;
        case NodeType::ThematicBreak:
            cr();
            lit(u"<hr />");
            cr();
            break;
        case NodeType::Table:
            if (entering) {
                cr();
                lit(u"<table>");
                cr();
            } else {
                if (inBody_) {
                    lit(u"</tbody>");
                    cr();
                    inBody_ = false;
                }
                lit(u"</table>");
                cr();
            }
            break;
        case NodeType::TableRow:
            if (entering) {
                if (n.header) {
                    lit(u"<thead>");
                    cr();
                } else if (!inBody_) {
                    lit(u"<tbody>");
                    cr();
                    inBody_ = true;
                }
                lit(u"<tr>");
                cr();
            } else {
                // Pad rows that have fewer cells than the table has columns.
                const Node& table = tree_[n.parent];
                int cells = 0;
                for (int c = n.firstChild; c >= 0; c = tree_[c].next) ++cells;
                const int columns = table.level;
                for (int i = cells; i < columns; ++i) {
                    lit(n.header ? u"<th></th>" : u"<td></td>");
                    cr();
                }
                lit(u"</tr>");
                cr();
                if (n.header) {
                    lit(u"</thead>");
                    cr();
                }
            }
            break;
        case NodeType::FrontMatter: break;  // metadata, not content
        case NodeType::TableCell: {
            const bool header = tree_[n.parent].header;
            if (entering) {
                lit(QStringLiteral("<%1%2>").arg(header ? u"th" : u"td", alignAttr(n.align)));
            } else {
                lit(header ? u"</th>" : u"</td>");
                cr();
            }
            break;
        }
        case NodeType::Text: text(n.literal); break;
        case NodeType::SoftBreak: lit(u"\n"); break;
        case NodeType::LineBreak:
            if (disableTags_ == 0)
                lit(u"<br />\n");
            else
                lit(u"\n");
            break;
        case NodeType::Code:
            tag(u"code");
            text(n.literal);
            tag(u"/code");
            break;
        case NodeType::HtmlInline:
            if (disableTags_ == 0)
                raw(n.literal);
            else
                lit(n.literal);
            break;
        case NodeType::Emph: tag(entering ? u"em" : u"/em"); break;
        case NodeType::Strong: tag(entering ? u"strong" : u"/strong"); break;
        case NodeType::Strike: tag(entering ? u"del" : u"/del"); break;
        case NodeType::Link:
            if (entering) {
                if (disableTags_ > 0) break;
                lit(u"<a href=\"");
                text(text::encodeUrl(n.url));
                lit(u"\"");
                if (!n.title.isEmpty()) {
                    lit(u" title=\"");
                    text(n.title);
                    lit(u"\"");
                }
                lit(u">");
            } else {
                tag(u"/a");
            }
            break;
        case NodeType::Image:
            if (entering) {
                if (disableTags_ == 0) {
                    lit(u"<img src=\"");
                    text(text::encodeUrl(n.url));
                    lit(u"\" alt=\"");
                }
                ++disableTags_;
            } else {
                --disableTags_;
                if (disableTags_ == 0) {
                    if (!n.title.isEmpty()) {
                        lit(u"\" title=\"");
                        text(n.title);
                    }
                    lit(u"\" />");
                }
            }
            break;
        }
    }

    const Tree& tree_;
    HtmlOptions options_;
    QString out_;
    int disableTags_ = 0;
    bool inBody_ = false;
};

}  // namespace

QString toHtml(const Tree& tree, const HtmlOptions& options) {
    return HtmlRenderer(tree, options).render();
}

}  // namespace plumamd
