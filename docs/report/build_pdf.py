#!/usr/bin/env python3
"""Render final-report.md to final-report.pdf with WeasyPrint.

Needs the `markdown` and `weasyprint` packages (WeasyPrint also needs Pango).
Relative links become GitHub links at REF, so the PDF points at the submitted tag.

    python3 docs/report/build_pdf.py [--ref final] [--font-dir DIR]

If the system lacks the DejaVu Serif italic faces, pass --font-dir with the
`ttf/` directory of the DejaVu 2.37 release.
"""
import argparse
import posixpath
import re
from pathlib import Path

import markdown
from weasyprint import HTML

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
REPO = "https://github.com/Mikail-Sadic-UT/Ray-Tracer"

CSS = """
@page {
  size: letter;
  margin: 0.8in 0.85in 0.75in 0.85in;
  @bottom-left { content: "ECE 379K · Hybrid Ray Tracer · Final Report";
                 font: 7.5pt "DejaVu Sans"; color: #555; }
  @bottom-right { content: counter(page); font: 7.5pt "DejaVu Sans"; color: #555; }
}
html { font: 9.6pt/1.38 "DejaVu Serif"; color: #222; }
h1, h2, h3 { font-family: "DejaVu Sans"; color: #143a5a; line-height: 1.2; }
h1 { font-size: 23pt; margin: 0 0 4pt; }
h2 { font-size: 15pt; margin: 14pt 0 6pt; padding-bottom: 2pt; border-bottom: 0.5pt solid #ddd; }
h3 { font-size: 11pt; margin: 10pt 0 4pt; }
h2, h3 { break-after: avoid; }
p { margin: 0 0 6pt; }
a { color: #1d5a8a; }
code { font: 0.86em "DejaVu Sans Mono"; }
blockquote { margin: 6pt 0 8pt; padding: 1pt 0 1pt 10pt; border-left: 2pt solid #9ab;
             color: #2a4a66; font-size: 0.95em; }
img { display: block; margin: 6pt auto 2pt; max-width: 100%; max-height: 3.6in; }
p:has(img) { margin: 0; }
table { border-collapse: collapse; width: 100%; margin: 4pt 0 8pt;
        font: 7.7pt/1.3 "DejaVu Sans"; break-inside: auto; }
th { background: #e8edf2; text-align: left; font-weight: bold; }
th, td { padding: 2pt 5pt; border-bottom: 0.5pt solid #ccc; vertical-align: top; }
tr { break-inside: avoid; }
ol { padding-left: 16pt; margin: 0 0 6pt; }
li { margin-bottom: 2pt; }
.fig { break-inside: avoid; }
.keep { break-inside: avoid; }
.label { margin: 6pt 0 2pt; }
img[src*="figure-4-"] { max-height: 1.8in; }
.side { display: flex; align-items: center; gap: 12pt; margin: 4pt 0 8pt; break-inside: avoid; }
.side-img { flex: 0 0 55%; }
.side-img img { margin: 0; max-height: none; width: 100%; }
.side-cap { flex: 1; margin: 0; }
"""


def github_url(target: str, ref: str) -> str:
    path, _, anchor = target.partition("#")
    full = posixpath.normpath(posixpath.join("docs/report", path))
    kind = "tree" if path.endswith("/") or (ROOT / full).is_dir() else "blob"
    url = f"{REPO}/{kind}/{ref}/{full}"
    return url + (f"#{anchor}" if anchor else "")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--ref", default="final", help="tag or commit the PDF links point at")
    parser.add_argument("--src", default=str(HERE / "final-report.md"))
    parser.add_argument("--font-dir", help="directory with DejaVuSerif*.ttf, if not installed")
    parser.add_argument("--out", default=str(HERE / "final-report.pdf"))
    args = parser.parse_args()

    text = Path(args.src).read_text(encoding="utf-8")
    text = re.sub(r"\\\n", "<br>\n", text)  # CommonMark hard line break
    body = markdown.markdown(text, extensions=["tables", "sane_lists"])

    def relink(m: re.Match) -> str:
        target = m.group(1)
        if re.match(r"^[a-z]+:", target) or target.startswith("#"):
            return m.group(0)
        return f'href="{github_url(target, args.ref)}"'

    body = re.sub(r'href="([^"]+)"', relink, body)
    # Keep a bold label paragraph (such as a member name) with the table under it.
    body = re.sub(r'<p>(<strong>[^<]*</strong>)</p>\s*<table>',
                  r'<div class="keep"><p class="label">\1</p><table>', body)
    body = re.sub(r'(<div class="keep">.*?</table>)', r'\1</div>', body, flags=re.S)
    # Figure 2 is compact: set its caption beside it to save page space.
    body = re.sub(r'<p>(<img [^>]*figure-2-[^>]*>)</p>\s*<p>(<strong>Figure 2\.</strong>.*?)</p>',
                  r'<div class="side"><div class="side-img">\1</div><p class="side-cap">\2</p></div>',
                  body, count=1, flags=re.S)
    # Keep each figure on the same page as its caption.
    body = re.sub(r'<p>(<img [^>]*>)</p>\s*<p>(<strong>Figure [^<]*</strong>.*?)</p>',
                  r'<div class="fig"><p>\1</p><p>\2</p></div>', body, flags=re.S)
    # Appendices do not count toward the page limit, so start them on a fresh page.
    body = body.replace("<h2>Appendix A", '<h2 style="break-before: page">Appendix A', 1)
    css = CSS
    if args.font_dir:
        faces = [("DejaVuSerif.ttf", "normal", "normal"), ("DejaVuSerif-Bold.ttf", "normal", "bold"),
                 ("DejaVuSerif-Italic.ttf", "italic", "normal"),
                 ("DejaVuSerif-BoldItalic.ttf", "italic", "bold")]
        css = "".join(
            f'@font-face {{ font-family: "DejaVu Serif"; src: url("file://{Path(args.font_dir).resolve() / f}"); '
            f"font-style: {st}; font-weight: {wt}; }}\n" for f, st, wt in faces) + css
    html = f"<html><head><meta charset='utf-8'><title>Hybrid Ray Tracer</title>" \
           f"<style>{css}</style></head><body>{body}</body></html>"
    HTML(string=html, base_url=str(HERE)).write_pdf(args.out)
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
