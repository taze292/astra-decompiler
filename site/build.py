#!/usr/bin/env python3
"""Build Astra's documentation with Python 3.11+ and no third-party packages.

The renderer intentionally supports the Markdown used in this repository:
headings, paragraphs, fenced code, lists, quotes, tables, links, and emphasis.
Raw HTML is escaped. Markdown stays the single source for GitHub and Pages.
"""

from __future__ import annotations

import argparse
import html
from html.parser import HTMLParser
import io
import json
import os
from pathlib import Path
import re
import shutil
from urllib.parse import quote, unquote, urlsplit, urlunsplit
from urllib.request import urlopen
import zipfile


ROOT = Path(__file__).resolve().parent.parent
# Only user guides are published.
PUBLIC_DOCUMENTS = ("INDEX", "GETTING_STARTED", "CUSTOMIZATION", "SETUPS", "OPTIONS", "BUILDING")
# Retire routes from earlier builds after their source reports have been removed.
RETIRED_DOCUMENTS = (
    "ARCHITECTURE", "ASTRA_MIGRATION", "ASTRA_PLAN", "ASTRA_VALIDATION",
    "CONTROL_FLOW_AUDIT", "GITHUB_PAGES", "INLINE_RECOVERY",
    "OBFUSCATED_CONTROL_FLOW", "PERFORMANCE", "READABILITY_REWRITE",
    "RELIABILITY_UPDATE", "REWRITE_PLAN", "UNIVERSAL_CONTROL_FLOW", "VALIDATION",
)
DISCORD_URL = "https://discord.gg/taze"
# Discord mark (Simple Icons, CC0); the stylesheet fills it with currentColor.
DISCORD_ICON = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M20.317 4.37a19.79 19.79 0 0 0-4.885-1.515.074.074 0 0 0-.079.037c-.21.375-.444.865-.608 1.25a18.27 18.27 0 0 0-5.487 0 12.64 12.64 0 0 0-.617-1.25.077.077 0 0 0-.079-.037A19.74 19.74 0 0 0 3.677 4.37a.07.07 0 0 0-.032.028C.533 9.046-.32 13.58.099 18.058a.082.082 0 0 0 .031.056 19.9 19.9 0 0 0 5.993 3.03.078.078 0 0 0 .084-.028c.462-.63.874-1.295 1.226-1.994a.076.076 0 0 0-.041-.106 13.1 13.1 0 0 1-1.872-.892.077.077 0 0 1-.008-.128c.126-.094.252-.192.372-.291a.074.074 0 0 1 .078-.01c3.928 1.793 8.18 1.793 12.062 0a.074.074 0 0 1 .078.009c.12.1.246.198.373.292a.077.077 0 0 1-.006.127 12.3 12.3 0 0 1-1.873.892.077.077 0 0 0-.041.107c.36.698.772 1.362 1.225 1.993a.076.076 0 0 0 .084.028 19.84 19.84 0 0 0 6.002-3.03.077.077 0 0 0 .032-.054c.5-5.177-.838-9.674-3.549-13.66a.061.061 0 0 0-.031-.03ZM8.02 15.331c-1.183 0-2.157-1.085-2.157-2.419 0-1.333.956-2.419 2.157-2.419 1.21 0 2.176 1.096 2.157 2.42 0 1.333-.956 2.418-2.157 2.418Zm7.975 0c-1.183 0-2.157-1.085-2.157-2.419 0-1.333.955-2.419 2.157-2.419 1.21 0 2.176 1.096 2.157 2.42 0 1.333-.946 2.418-2.157 2.418Z"/></svg>'
# The in-browser decompiler, built by site/build_wasm.py.
WASM_DIRECTORY = ROOT / "artifacts" / "site-wasm"
LIST_ITEM = re.compile(r"^(\s*)([-+*]|\d+[.)])\s+(.+)$")
FENCE = re.compile(r"^\s*(`{3,}|~{3,})([^`~]*)$")


def icon(name: str) -> str:
    return f'<svg class="icon" aria-hidden="true"><use href="assets/icons.svg#{name}"/></svg>'


def new_tab_links(page: str) -> str:
    """Open external web links in new tabs; keep site navigation in place."""
    def update(match: re.Match[str]) -> str:
        tag = match[0]
        href = re.search(r'\bhref="([^"]*)"', tag)
        if not href:
            return tag
        destination = urlsplit(html.unescape(href[1]))
        if destination.scheme.lower() not in {"http", "https"} and not destination.netloc:
            return tag
        return tag[:-1] + ' target="_blank" rel="noopener noreferrer">'
    return re.sub(r"<a\b[^>]*>", update, page)


def copy_fonts(output: Path) -> None:
    """Self-host fonts from the official distribution; keep binaries out of Git."""
    cache = ROOT / "artifacts" / "site-fonts"
    cache.mkdir(parents=True, exist_ok=True)
    destination = output / "assets" / "fonts"
    destination.mkdir(parents=True, exist_ok=True)
    for family in ("Satoshi",):
        cached = cache / f"{family}.woff2"
        if not cached.is_file():
            url = f"https://api.fontshare.com/v2/fonts/download/{family.lower()}"
            with urlopen(url, timeout=60) as response:
                package = response.read(16 * 1024 * 1024 + 1)
            if len(package) > 16 * 1024 * 1024:
                raise ValueError(f"{family} font package exceeds the size limit")
            with zipfile.ZipFile(io.BytesIO(package)) as archive:
                candidates = [entry for entry in archive.infolist()
                              if Path(entry.filename).name == f"{family}-Variable.woff2"]
                if len(candidates) != 1 or candidates[0].file_size > 1024 * 1024:
                    raise ValueError(f"Unexpected {family} font package")
                data = archive.read(candidates[0])
            if not data.startswith(b"wOF2"):
                raise ValueError(f"Invalid {family} WOFF2 font")
            cached.write_bytes(data)
        shutil.copyfile(cached, destination / cached.name)


def table_cells(line: str) -> list[str]:
    """Keep escaped pipes and pipes inside code spans in their original cell."""
    line = line.strip().removeprefix("|").removesuffix("|")
    cells, current, code_ticks = [], [], 0
    index = 0
    while index < len(line):
        char = line[index]
        if char == "\\" and index + 1 < len(line):
            current.extend(line[index:index + 2])
            index += 2
            continue
        if char == "`":
            end = index + 1
            while end < len(line) and line[end] == "`":
                end += 1
            count = end - index
            code_ticks = count if code_ticks == 0 else (0 if count == code_ticks else code_ticks)
            current.append(line[index:end])
            index = end
            continue
        if char == "|" and code_ticks == 0:
            cells.append("".join(current).strip())
            current = []
        else:
            current.append(char)
        index += 1
    return cells + ["".join(current).strip()]


def table_separator(line: str) -> bool:
    return "|" in line and all(re.fullmatch(r":?-{3,}:?", cell) for cell in table_cells(line))


def plain_text(text: str) -> str:
    text = re.sub(r"!?\[([^\]]+)\]\([^)]*\)", r"\1", text)
    return re.sub(r"[`*_]", "", text)


class Markdown:
    def __init__(self, source: Path, pages: dict[Path, str], repository: str, ref: str):
        self.source = source
        self.pages = pages
        self.repository = repository
        self.ref = ref
        self.headings: list[tuple[int, str, str]] = []
        self.slug_counts: dict[str, int] = {}

    def source_url(self, path: Path) -> str:
        relative = path.relative_to(ROOT).as_posix()
        return f"https://github.com/{self.repository}/blob/{quote(self.ref, safe='')}/{quote(relative, safe='/')}"

    def link(self, target: str) -> str:
        target = target.strip().removeprefix("<").removesuffix(">")
        parts = urlsplit(target)
        if parts.scheme:
            return target if parts.scheme.lower() in {"https", "http", "mailto"} else "#"
        if parts.netloc:
            return "#"
        if not parts.path:
            return target
        # Resolve against the Markdown file, not the generated page's directory.
        path = (self.source.parent / unquote(parts.path)).resolve()
        if not path.is_relative_to(ROOT):
            raise ValueError(f"Link leaves the repository in {self.source}: {target}")
        destination = self.pages.get(path)
        if destination:
            return urlunsplit(("", "", destination, parts.query, parts.fragment))
        if path == ROOT / "docs" / "Luau-LICENSE.txt":
            return "luau-license.txt"
        if path.is_relative_to(ROOT / "site" / "assets"):
            if not path.is_file():
                raise ValueError(f"Missing site asset: {path}")
            return "assets/" + quote(path.relative_to(ROOT / "site" / "assets").as_posix(), safe="/")
        if not path.exists():
            raise ValueError(f"Missing local link in {self.source.relative_to(ROOT)}: {target}")
        return self.source_url(path) + (f"#{parts.fragment}" if parts.fragment else "")

    def inline(self, text: str) -> str:
        # Protect code and links before emphasis processing so source stays literal.
        tokens: list[str] = []

        def protect(value: str) -> str:
            tokens.append(value)
            return f"\x00{len(tokens) - 1}\x00"

        text = re.sub(
            r"(`+)(.+?)\1",
            lambda match: protect(f"<code>{html.escape(match[2])}</code>"), text,
        )

        def render_link(match: re.Match[str]) -> str:
            image, label, target = match[1], match[2], match[3]
            destination = html.escape(self.link(target), quote=True)
            if image:
                return protect(f'<img src="{destination}" alt="{html.escape(plain_text(label), quote=True)}" loading="lazy">')
            # Code spans in labels already belong to this invocation's tokens.
            # Format the label here instead of creating a second token namespace.
            label = html.escape(label)
            label = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", label)
            label = re.sub(r"(?<!\*)\*([^*]+)\*(?!\*)", r"<em>\1</em>", label)
            return protect(f'<a href="{destination}">{label}</a>')

        text = re.sub(r"(!?)\[([^\]]+)\]\((<[^>]+>|[^\s)]+)\)", render_link, text)
        text = html.escape(text)
        text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
        text = re.sub(r"(?<!\*)\*([^*]+)\*(?!\*)", r"<em>\1</em>", text)
        text = re.sub(r"\\([\\`*_{}\[\]()#+\-.!|>])", r"\1", text)
        # Links may themselves contain protected inline code in their labels.
        while re.search(r"\x00(\d+)\x00", text):
            text = re.sub(r"\x00(\d+)\x00", lambda match: tokens[int(match[1])], text)
        return text

    def slug(self, title: str) -> str:
        base = re.sub(r"[^\w\- ]", "", plain_text(title).lower()).replace(" ", "-") or "section"
        count = self.slug_counts.get(base, 0)
        self.slug_counts[base] = count + 1
        return base if count == 0 else f"{base}-{count}"

    def render(self, text: str) -> str:
        lines = text.splitlines()
        output: list[str] = []
        index = 0
        while index < len(lines):
            line = lines[index]
            if not line.strip():
                index += 1
                continue
            fence = FENCE.match(line)
            if fence:
                marker, language = fence[1], fence[2].strip().split(" ", 1)[0]
                code: list[str] = []
                index += 1
                while index < len(lines) and not re.fullmatch(r"\s*" + re.escape(marker[0]) + "{" + str(len(marker)) + r",}\s*", lines[index]):
                    code.append(lines[index])
                    index += 1
                if index == len(lines):
                    raise ValueError(f"Unclosed code fence in {self.source}")
                language_class = f' class="language-{html.escape(language, quote=True)}"' if re.fullmatch(r"[\w+-]+", language) else ""
                label = html.escape(language or "text")
                output.append(f'<div class="code-block"><span class="code-label">{label}</span><pre><code{language_class}>{html.escape(chr(10).join(code))}\n</code></pre></div>')
                index += 1
                continue
            heading = re.match(r"^(#{1,6})\s+(.+?)(?:\s+#+)?$", line)
            if heading:
                level, title = len(heading[1]), heading[2]
                slug = self.slug(title)
                self.headings.append((level, plain_text(title), slug))
                output.append(f'<h{level} id="{slug}">{self.inline(title)}</h{level}>')
                index += 1
                continue
            if re.fullmatch(r"\s*(?:-{3,}|\*{3,}|_{3,})\s*", line):
                output.append("<hr>")
                index += 1
                continue
            if index + 1 < len(lines) and table_separator(lines[index + 1]):
                headers = table_cells(line)
                alignments = table_cells(lines[index + 1])
                if len(headers) != len(alignments):
                    raise ValueError(f"Mismatched table header in {self.source}")
                output.append('<div class="table-scroll" tabindex="0" role="region" aria-label="Scrollable table"><table><thead><tr>')
                output.extend(f'<th scope="col">{self.inline(cell)}</th>' for cell in headers)
                output.append("</tr></thead><tbody>")
                index += 2
                while index < len(lines) and lines[index].strip() and "|" in lines[index]:
                    cells = table_cells(lines[index])
                    if len(cells) != len(headers):
                        raise ValueError(f"Mismatched table row in {self.source}: {lines[index]}")
                    output.append("<tr>" + "".join(f"<td>{self.inline(cell)}</td>" for cell in cells) + "</tr>")
                    index += 1
                output.append("</tbody></table></div>")
                continue
            item = LIST_ITEM.match(line)
            if item:
                base_indent = len(item[1])
                ordered = item[2][0].isdigit()
                tag = "ol" if ordered else "ul"
                output.append(f"<{tag}>")
                while index < len(lines):
                    item = LIST_ITEM.match(lines[index])
                    if not item or len(item[1]) != base_indent or item[2][0].isdigit() != ordered:
                        break
                    body = [item[3]]
                    index += 1
                    while index < len(lines):
                        next_line = lines[index]
                        if next_line and len(next_line) - len(next_line.lstrip()) > base_indent:
                            body.append(next_line[min(len(item[1]) + len(item[2]) + 1, len(next_line) - len(next_line.lstrip())):])
                            index += 1
                        elif not next_line.strip() and index + 1 < len(lines) and LIST_ITEM.match(lines[index + 1]):
                            index += 1
                            break
                        else:
                            break
                    output.append("<li>" + self.render("\n".join(body)) + "</li>")
                output.append(f"</{tag}>")
                continue
            if line.startswith(">"):
                body = []
                while index < len(lines) and lines[index].startswith(">"):
                    body.append(lines[index].removeprefix(">").removeprefix(" "))
                    index += 1
                output.append("<blockquote>" + self.render("\n".join(body)) + "</blockquote>")
                continue
            paragraph = [line.strip()]
            index += 1
            while index < len(lines) and lines[index].strip():
                candidate = lines[index]
                if FENCE.match(candidate) or re.match(r"^#{1,6}\s", candidate) or LIST_ITEM.match(candidate) or candidate.startswith(">"):
                    break
                if index + 1 < len(lines) and table_separator(lines[index + 1]):
                    break
                paragraph.append(candidate.strip())
                index += 1
            output.append("<p>" + self.inline(" ".join(paragraph)) + "</p>")
        return "\n".join(output)


class LinkInventory(HTMLParser):
    def __init__(self):
        super().__init__()
        self.links: list[str] = []
        self.ids: set[str] = set()

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if "id" in values:
            if values["id"] in self.ids:
                raise ValueError(f'Duplicate HTML id: {values["id"]}')
            self.ids.add(values["id"])
        for attribute in ("href", "src"):
            if values.get(attribute):
                self.links.append(values[attribute])


def check_links(output: Path) -> int:
    inventories = {}
    for page in [*output.glob("*.html"), *(output / "assets").rglob("*.svg")]:
        inventory = LinkInventory()
        inventory.feed(page.read_text(encoding="utf-8"))
        inventories[page.resolve()] = inventory
    checked = 0
    for page, inventory in inventories.items():
        for target in inventory.links:
            parts = urlsplit(target)
            if parts.scheme or parts.netloc:
                continue
            if parts.path.startswith("/"):
                raise ValueError(f"Root-relative link breaks project Pages: {target}")
            destination = (page.parent / unquote(parts.path)).resolve() if parts.path else page
            if not destination.is_relative_to(output.resolve()) or not destination.is_file():
                raise ValueError(f"Broken site link in {page.name}: {target}")
            if parts.fragment and destination in inventories and unquote(parts.fragment) not in inventories[destination].ids:
                raise ValueError(f"Broken site anchor in {page.name}: {target}")
            checked += 1
    return checked


def document_title(source: Path) -> str:
    if source.name == "THIRD_PARTY_NOTICES.md":
        return "Third-party notices"
    for line in source.read_text(encoding="utf-8-sig").splitlines():
        if line.startswith("# "):
            return plain_text(line[2:])
    return source.stem.replace("_", " ").title()


def topbar(current: str, release_url: str, menu: bool = False) -> str:
    """Shared header for the docs and decompiler pages."""
    links = "".join(
        f'<a href="{href}"' + (' aria-current="page"' if href == current else "") + f">{label}</a>"
        for href, label in (("docs.html", "Docs"), ("decompile.html", "Decompile"))
    )
    links += f'<a class="hide-small" href="{release_url}">Download</a>'
    links += f'<a class="discord-inline" href="{DISCORD_URL}" aria-label="Join the Astra Discord" title="Discord">{DISCORD_ICON}</a>'
    toggle = '<button type="button" class="menu-toggle" aria-controls="docs-nav" aria-expanded="false">Menu</button>' if menu else ""
    return f'<header class="topbar"><a class="brand" href="index.html" aria-label="Astra home">Astra</a><nav aria-label="Site">{links}</nav>{toggle}</header>'


def fill(template: str, values: dict[str, str], name: str) -> str:
    """Replace @@KEY@@ placeholders; values are trusted HTML built here."""
    for key, value in values.items():
        template = template.replace("@@" + key + "@@", value)
    if re.search(r"@@[A-Z_]+@@", template):
        raise ValueError(f"Unresolved template variable in {name}")
    return template


def build(output: Path, repository: str, ref: str) -> None:
    documents = [ROOT / "docs" / f"{name}.md" for name in PUBLIC_DOCUMENTS]
    pages = {source.resolve(): ("docs.html" if source.stem == "INDEX" else source.stem.lower().replace("_", "-") + ".html") for source in documents}
    if len(set(pages.values())) != len(pages):
        raise ValueError("Documentation filenames produce duplicate site routes")
    for name in ("astra.js", "astra.wasm"):
        if not (WASM_DIRECTORY / name).is_file():
            raise SystemExit(f"{WASM_DIRECTORY / name} is missing: run site/build_wasm.py first")
    output.mkdir(parents=True, exist_ok=True)
    # Retire previously generated pages, including in reused previews.
    # Touch only known generated routes directly inside the output directory.
    retired = {path.stem.lower().replace("_", "-") + ".html" for path in (ROOT / "docs").glob("*.md")}
    retired.update(name.lower().replace("_", "-") + ".html" for name in RETIRED_DOCUMENTS)
    retired.update(("repository.html", "development.html", "third-party-notices.html"))
    for route in retired - set(pages.values()) - {"index.html"}:
        stale = output / route
        if stale.is_file() and stale.resolve().parent == output.resolve():
            stale.unlink()
    for stale_name in ("theme.js", "search-index.json", "assets/fonts/Switzer.woff2"):
        stale = output / stale_name
        if stale.is_file():
            stale.unlink()
    shutil.copyfile(ROOT / "site" / "styles.css", output / "styles.css")
    shutil.copyfile(ROOT / "site" / "app.js", output / "app.js")
    shutil.copytree(ROOT / "site" / "assets", output / "assets", dirs_exist_ok=True)
    copy_fonts(output)
    shutil.copyfile(ROOT / "docs" / "Luau-LICENSE.txt", output / "luau-license.txt")
    for name in ("astra.js", "astra.wasm"):
        shutil.copyfile(WASM_DIRECTORY / name, output / name)
    (output / ".nojekyll").write_text("", encoding="utf-8")
    titles = {source: document_title(source) for source in documents}
    repository_url = f"https://github.com/{repository}"
    release_url = repository_url + "/releases/latest"
    version_match = re.search(r"project\(AstraDecompiler VERSION ([\d.]+)", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not version_match:
        raise ValueError("Astra version is missing from CMakeLists.txt")
    version = version_match[1]
    shared = {
        "RELEASE_URL": html.escape(release_url, quote=True), "DISCORD_URL": html.escape(DISCORD_URL, quote=True),
        "DISCORD_ICON": DISCORD_ICON, "VERSION": html.escape(version, quote=True),
        "ICON_BOOK": icon("book"), "ICON_CODE": icon("code"), "ICON_DOWNLOAD": icon("download"), "ICON_UPLOAD": icon("upload"),
    }
    landing = fill((ROOT / "site" / "landing.html").read_text(encoding="utf-8"), shared, "landing.html")
    (output / "index.html").write_text(new_tab_links(landing), encoding="utf-8", newline="\n")
    decompile = fill((ROOT / "site" / "decompile.html").read_text(encoding="utf-8"),
                     {**shared, "TOPBAR": topbar("decompile.html", release_url)}, "decompile.html")
    (output / "decompile.html").write_text(new_tab_links(decompile), encoding="utf-8", newline="\n")
    script = fill((ROOT / "site" / "decompile.js").read_text(encoding="utf-8"), {"VERSION": version}, "decompile.js")
    (output / "decompile.js").write_text(script, encoding="utf-8", newline="\n")

    labels = {"INDEX": "Introduction", "GETTING_STARTED": "Installation", "CUSTOMIZATION": "Customization", "SETUPS": "CLI and integrations", "OPTIONS": "All options", "BUILDING": "Build from source"}
    for source in documents:
        renderer = Markdown(source, pages, repository, ref)
        body = renderer.render(source.read_text(encoding="utf-8-sig"))
        if source.stem == "INDEX":
            body = body.replace("<ul>", '<ul class="doc-cards">', 1)
        navigation = "".join(
            f'<li><a href="{pages[document.resolve()]}"' + (' aria-current="page"' if document == source else "") + f">{html.escape(labels[document.stem])}</a></li>"
            for document in documents
        )
        mobile = f'<div class="mobile-links"><a href="decompile.html">Decompile bytecode</a><a href="{release_url}">Download</a><a href="{DISCORD_URL}">Discord</a></div>'
        toc = "".join(f'<li class="toc-level-{level}"><a href="#{slug}">{html.escape(title)}</a></li>' for level, title, slug in renderer.headings if level in (2, 3))
        toc_html = f'<aside class="toc" aria-label="On this page"><p>On this page</p><ul>{toc}</ul></aside>' if toc else '<aside class="toc" aria-hidden="true"></aside>'
        source_url = html.escape(renderer.source_url(source), quote=True)
        position = documents.index(source)
        adjacent = []
        for offset, direction in ((-1, "Previous"), (1, "Next")):
            if 0 <= position + offset < len(documents):
                neighbor = documents[position + offset]
                adjacent.append(f'<a class="{direction.lower()}" href="{pages[neighbor.resolve()]}"><span>{direction}</span>{html.escape(labels[neighbor.stem])}</a>')
        page = f'''<!doctype html>
<html lang="en">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <meta name="description" content="Astra documentation: install, configure, and integrate the Luau decompiler.">
    <title>{html.escape(titles[source])} · Astra</title>
    <link rel="icon" href="assets/favicon.svg" type="image/svg+xml">
    <link rel="preload" href="assets/fonts/Satoshi.woff2" as="font" type="font/woff2" crossorigin>
    <link rel="stylesheet" href="styles.css">
    <script src="app.js" defer></script>
</head>
<body class="docs">
    <a class="skip-link" href="#content">Skip to content</a>
    {topbar("docs.html", release_url, menu=True)}
    <div class="docs-layout">
        <nav id="docs-nav" class="sidebar" aria-label="Documentation"><ul>{navigation}</ul>{mobile}</nav>
        <main id="content" class="doc" tabindex="-1">
            <article>{body}</article>
            <nav class="pager" aria-label="Documentation pages">{"".join(adjacent)}</nav>
            <footer class="doc-footer"><span>Astra v{html.escape(version)}</span><a href="{source_url}">Edit on GitHub</a><a href="{DISCORD_URL}">Discord</a></footer>
        </main>
        {toc_html}
    </div>
</body>
</html>
'''
        (output / pages[source.resolve()]).write_text(new_tab_links(page), encoding="utf-8", newline="\n")
    checked = check_links(output)
    print(f"Built the landing page, the decompiler, and {len(documents)} guides; checked {checked} local links and anchors.")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "artifacts" / "pages")
    parser.add_argument("--repository", default=os.environ.get("GITHUB_REPOSITORY", "taze292/astra-decompiler"), help="GitHub owner/repository used for source links")
    parser.add_argument("--ref", default=os.environ.get("GITHUB_SHA", "main"), help="Branch or commit used for source links")
    arguments = parser.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", arguments.repository):
        parser.error("--repository must be a GitHub owner/repository")
    if not arguments.ref or any(ord(char) < 32 for char in arguments.ref):
        parser.error("--ref must be a branch or commit")
    build(arguments.output.resolve(), arguments.repository, arguments.ref)


if __name__ == "__main__":
    main()
