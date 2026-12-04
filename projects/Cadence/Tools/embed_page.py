#!/usr/bin/env python3
"""Writes Resources/cadence.html, the copy of Web/cadence.html that the plug-in embeds.

The copy is pure ASCII: non-ASCII characters become \\uXXXX escapes in scripts, CSS
escapes in styles and &#x...; references elsewhere. Some web views (WebKitGTK, for one)
ignore the page's charset for pages a plug-in serves itself, which would break the text
and the scripts' regular expressions.

Run it after editing Web/cadence.html:  python3 Tools/embed_page.py
"""
import pathlib
import re

root = pathlib.Path(__file__).resolve().parent.parent
page = (root / "Web" / "cadence.html").read_text(encoding="utf-8")


def js_escape(text):
    out = []
    for ch in text:
        cp = ord(ch)
        if cp < 128:
            out.append(ch)
        elif cp <= 0xFFFF:
            out.append("\\u%04x" % cp)
        else:  # a surrogate pair
            cp -= 0x10000
            out.append("\\u%04x\\u%04x" % (0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF)))
    return "".join(out)


def css_escape(text):
    return "".join(ch if ord(ch) < 128 else "\\%x " % ord(ch) for ch in text)


def html_escape(text):
    return "".join(ch if ord(ch) < 128 else "&#x%x;" % ord(ch) for ch in text)


parts = re.split(r"(<script\b[^>]*>.*?</script>|<style\b[^>]*>.*?</style>)", page, flags=re.S)
ascii_page = "".join(js_escape(p) if p.startswith("<script")
                     else css_escape(p) if p.startswith("<style")
                     else html_escape(p)
                     for p in parts)
assert ascii_page.isascii()

(root / "Resources" / "cadence.html").write_text(ascii_page, encoding="ascii", newline="\n")
print("Wrote Resources/cadence.html (%d bytes)" % len(ascii_page))
