// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL
//
// MD-19: SVG rewritten so that Qt draws it as browsers do: custom properties, light and dark
// styles, colours with alpha, feDropShadow, stray <clipPath>s and class rules.

#include <QTest>

#include "core/SvgCss.h"

using plumacode::svgcss::dependsOnAppearance;
using plumacode::svgcss::resolve;

namespace {

const QByteArray kThemed = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\">\n"
    "<style>\n"
    "svg{--bg:#FBFBFD;--ink:#1D1C26;--tint:rgba(91,83,232,.12)}\n"
    "@media (prefers-color-scheme:dark){svg{--bg:#15141C;--ink:#ECEBF3}.only-dark{fill:#123456}}\n"
    ".f-ink{fill:var(--ink)}.f-tint{fill:var(--tint)}\n"
    "</style>\n"
    "<rect width=\"10\" height=\"10\" fill=\"var(--bg)\"/>\n"
    "<rect class=\"f-ink\" width=\"5\" height=\"5\"/>\n"
    "</svg>\n";

}  // namespace

class TestSvgCss : public QObject {
    Q_OBJECT

private slots:
    void plainSvgIsUntouched() {
        const QByteArray svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><rect fill=\"#ff0000\" width=\"1\" height=\"1\"/></svg>";
        QCOMPARE(resolve(svg, false), svg);
        QCOMPARE(resolve(svg, true), svg);
        const QByteArray gzip("\x1f\x8b\x08\x00var(--x)", 13);
        QCOMPARE(resolve(gzip, false), gzip);
        QVERIFY(!dependsOnAppearance(svg));
    }

    void variablesTakeTheLightValues() {
        const QByteArray out = resolve(kThemed, false);
        QVERIFY(dependsOnAppearance(kThemed));
        QVERIFY(!out.contains("var("));
        QVERIFY(out.contains("fill=\"#FBFBFD\""));
        QVERIFY(out.contains("fill:#1D1C26"));
        // The declarations themselves are gone: Qt drops a whole style sheet over them.
        QVERIFY(!out.contains("--bg"));
        // The dark block is dropped, its plain rules too.
        QVERIFY(!out.contains("prefers-color-scheme"));
        QVERIFY(!out.contains("only-dark"));
    }

    void variablesTakeTheDarkValues() {
        const QByteArray out = resolve(kThemed, true);
        QVERIFY(out.contains("fill=\"#15141C\""));
        QVERIFY(out.contains("fill:#ECEBF3"));
        QVERIFY(!out.contains("#1D1C26"));
        // The dark block's plain rules become rules of the sheet.
        QVERIFY(out.contains(".only-dark{fill:#123456}"));
        QVERIFY(!out.contains("@media"));
    }

    void fallbacksAndNestedVariables() {
        const QByteArray svg = "<svg><style>svg{--a:var(--b);--b:#00ff00}</style>"
                               "<rect fill=\"var(--a)\"/><rect fill=\"var(--missing, #0000ff)\"/><rect fill=\"var(--missing)\"/></svg>";
        const QByteArray out = resolve(svg, false);
        QVERIFY(out.contains("fill=\"#00ff00\""));
        QVERIFY(out.contains("fill=\"#0000ff\""));
        QVERIFY(out.contains("fill=\"var(--missing)\""));  // unknown, left as it is
    }

    void otherMediaRulesStay() {
        const QByteArray svg = "<svg><style>@media print{.a{fill:red}}.b{fill:var(--c, blue)}</style></svg>";
        QVERIFY(resolve(svg, false).contains("@media print{.a{fill:red}}"));
    }

    void coloursWithAlphaBecomeAnOpacity() {
        const QByteArray out = resolve(kThemed, false);
        QVERIFY(out.contains("fill:rgb(91,83,232);fill-opacity:0.12"));
        const QByteArray attrs = "<svg><rect fill=\"rgba(255, 0, 0, 50%)\"/><rect stroke=\"#00FF0080\"/>"
                                 "<rect fill=\"#f008\" fill-opacity=\"1\"/><stop stop-color=\"rgb(0 0 255 / 0.25)\"/></svg>";
        const QByteArray o = resolve(attrs, false);
        QVERIFY(o.contains("fill=\"rgb(255,0,0)\" fill-opacity=\"0.5\""));
        QVERIFY(o.contains("stroke=\"rgb(0,255,0)\" stroke-opacity=\"0.502\""));
        // An opacity of its own is kept, not given twice.
        QVERIFY(o.contains("<rect fill=\"rgb(255,0,0)\" fill-opacity=\"1\"/>"));
        QVERIFY(o.contains("stop-color=\"rgb(0,0,255)\" stop-opacity=\"0.25\""));
        // Without alpha, nothing changes.
        const QByteArray opaque = "<svg><rect fill=\"rgb(1,2,3)\"/><rect fill=\"#123456\"/></svg>";
        QCOMPARE(resolve(opaque, false), opaque);
    }

    void dropShadowsAreExpanded() {
        const QByteArray svg = "<svg><filter id=\"s\"><feDropShadow dx=\"0\" dy=\"3\" stdDeviation=\"3.5\" flood-opacity=\".22\"/></filter></svg>";
        const QByteArray out = resolve(svg, false);
        QVERIFY(!out.contains("feDropShadow"));
        QVERIFY(out.contains("<feGaussianBlur in=\"SourceAlpha\" stdDeviation=\"3.5\""));
        QVERIFY(out.contains("dx=\"0\" dy=\"3\""));
        QVERIFY(out.contains("flood-color=\"black\" flood-opacity=\".22\""));
        QVERIFY(out.contains("<feMergeNode in=\"SourceGraphic\"/>"));
    }

    void strayClipPathsGoIntoDefs() {
        const QByteArray svg = "<svg><clipPath id=\"c\"><rect width=\"1\" height=\"1\"/></clipPath>"
                               "<defs><mask id=\"m\"><rect/></mask></defs></svg>";
        const QByteArray out = resolve(svg, false);
        QVERIFY(out.contains("<defs><clipPath id=\"c\"><rect width=\"1\" height=\"1\"/></clipPath></defs>"));
        QVERIFY(out.contains("<defs><mask id=\"m\"><rect/></mask></defs>"));  // already inside: as it was
    }

    void simpleRulesAreWrittenIntoTheElements() {
        const QByteArray svg = "<svg><style>text{fill:#111;font-size:12px}.muted{stroke:#666;fill:none}.big{font-size:20px}</style>"
                               "<line class=\"muted\" stroke-width=\"4\"/><text class=\"big\" style=\"fill:#f00\">a</text><rect/></svg>";
        const QByteArray out = resolve(svg, false);
        QVERIFY(out.contains("<line class=\"muted\" stroke-width=\"4\" style=\"stroke:#666;fill:none\"/>"));
        // Tag, then class; the element's own style last.
        QVERIFY(out.contains("<text class=\"big\" style=\"fill:#f00;font-size:20px\">"));
        QVERIFY(out.contains("<rect/>"));  // matched by nothing
        // Complex selectors are left to Qt.
        const QByteArray complex = "<svg><style>g .a{fill:red}</style><rect class=\"a\"/></svg>";
        QVERIFY(resolve(complex, false).contains("<rect class=\"a\"/>"));
    }
};

QTEST_GUILESS_MAIN(TestSvgCss)
#include "tst_svgcss.moc"
