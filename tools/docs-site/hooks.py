"""MkDocs hooks for docs.openrts.dev.

docs/ has no English index of its own (docs/ru/README.md is the Russian
one), so the start page is made here from the documents' own first
headings: no second list to keep in step. Sections get readable names.
"""

import re

from mkdocs.structure.files import File

SECTIONS = {"ru": "Русский", "reverse": "RTS reverse engineering", "images": None}
RU_SECTIONS = {"reverse": "Разбор RTS"}


def _title(text, fallback):
    match = re.search(r"^#\s+(.+?)\s*$", text, re.M)
    return match.group(1) if match else fallback


def on_files(files, config):
    if files.get_file_from_path("index.md") or files.get_file_from_path("README.md"):
        return files
    english, reverse = [], []
    for f in files.documentation_pages():
        path = f.src_uri
        if path.startswith("ru/"):
            continue
        with open(f.abs_src_path, encoding="utf-8") as stream:
            title = _title(stream.read(), path)
        (reverse if path.startswith("reverse/") else english).append((title, path))
    lines = [
        "# Документация openRTS",
        "",
        "**[Русская документация →](ru/README.md)** — то же на русском,",
        "основной текст английский: при расхождении верен он.",
        "",
        "Сайт собирается из папки `docs/` репозитория при каждом изменении.",
        "",
        "## English",
        "",
    ]
    lines += [f"- [{t}]({p})" for t, p in sorted(english, key=lambda e: e[0].lower())]
    lines += ["", "## RTS reverse engineering", ""]
    lines += [f"- [{t}]({p})" for t, p in sorted(reverse, key=lambda e: e[0].lower())]
    files.append(File.generated(config, "index.md", content="\n".join(lines) + "\n"))
    return files


def on_nav(nav, config, files):
    def rename(items, names):
        for item in items:
            if item.is_section:
                key = item.title.lower()
                if key in names and names[key]:
                    item.title = names[key]
                rename(item.children, RU_SECTIONS if item.title == "Русский" else {})
    rename(nav.items, SECTIONS)
    return nav
