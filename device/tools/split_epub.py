#!/usr/bin/env python3
"""Split oversized EPUB chapters so CrossInk on the X3 (ESP32-C3, no PSRAM) can lay them out.

v2.0 aborts section layout for low heap on very large spine files (seen: 425 KB single-file novel).
Usage: split_epub.py OUT_DIR BOOK.epub [...]   — writes the X3 copy of every book to OUT_DIR (unchanged if nothing needs splitting), originals untouched.
"""
import copy, os, posixpath, re, shutil, sys, zipfile
import xml.etree.ElementTree as ET
from urllib.parse import quote, unquote  # hrefs may be percent-encoded (spaces in file names)

SPLIT_OVER = 100_000  # bytes; chapters at or below this are left alone
PART_TARGET = 50_000
XHTML = "http://www.w3.org/1999/xhtml"
ET.register_namespace("", XHTML)
ET.register_namespace("epub", "http://www.idpf.org/2007/ops")
ET.register_namespace("m", "http://www.w3.org/1998/Math/MathML")
ET.register_namespace("svg", "http://www.w3.org/2000/svg")
ET.register_namespace("xlink", "http://www.w3.org/1999/xlink")


def size(el):
    return len(ET.tostring(el))


def chunk(container):
    """Return lists of top-level nodes, each list ~PART_TARGET; oversize children are split recursively
    and wrapped in a shallow copy of themselves."""
    parts, cur, cur_size = [], [], 0
    for child in list(container):
        s = size(child)
        if s > PART_TARGET and len(child):
            if cur:
                parts.append(cur); cur, cur_size = [], 0
            for i, sub in enumerate(chunk(child)):
                wrap = copy.copy(child); wrap[:] = sub; wrap.text = child.text if i == 0 else None
                wrap.attrib = dict(child.attrib)  # copy.copy shares attrib; popping id below would strip part 0's too
                if i:
                    wrap.attrib.pop("id", None)
                parts.append([wrap])
            continue
        if cur and cur_size + s > PART_TARGET:
            parts.append(cur); cur, cur_size = [], 0
        cur.append(child); cur_size += s
    if cur:
        parts.append(cur)
    return parts


def split_doc(raw):
    root = ET.fromstring(raw)
    body = root.find(f"{{{XHTML}}}body")
    parts = chunk(body)
    docs = []
    for nodes in parts:
        r = copy.deepcopy(root)
        b = r.find(f"{{{XHTML}}}body")
        b[:] = [copy.deepcopy(n) for n in nodes]
        b.text = body.text if not docs else None
        docs.append(r)
    return docs


def ids(el):
    return {e.get("id") for e in el.iter() if e.get("id")}


def text(el):
    return re.sub(r"\s+", "", "".join(el.itertext()))


def process(src, out_dir):
    zin = zipfile.ZipFile(src)
    files = {n: zin.read(n) for n in zin.namelist()}
    container = files["META-INF/container.xml"].decode()
    opf_path = re.search(r'full-path="([^"]+)"', container).group(1)
    opf_dir = posixpath.dirname(opf_path)
    opf = files[opf_path].decode()

    new_files, id_home = {}, {}  # id_home: (orig zip path, id) -> new basename
    renamed = {}  # orig zip path -> [basenames of parts]
    for m in re.finditer(r"<item\b[^>]*>", opf):
        tag = m.group(0)
        if "application/xhtml+xml" not in tag:
            continue
        href = re.search(r'href="([^"]+)"', tag).group(1)
        path = posixpath.normpath(posixpath.join(opf_dir, unquote(href)))
        if len(files[path]) <= SPLIT_OVER:
            continue
        docs = split_doc(files[path])
        if len(docs) < 2:
            print(f"  {path}: {len(files[path])} B but no split point, left alone")
            continue
        stem, ext = posixpath.splitext(posixpath.basename(path))
        names = [posixpath.basename(path)] + [f"{stem}_p{i}{ext}" for i in range(1, len(docs))]
        renamed[path] = names
        for name, d in zip(names, docs):
            for i in ids(d):
                id_home[(path, i)] = name
            new_files[posixpath.join(posixpath.dirname(path), name)] = d
        # self-check: no text lost or duplicated
        body_text = text(ET.fromstring(files[path]).find(f"{{{XHTML}}}body"))
        assert body_text == "".join(text(d.find(f"{{{XHTML}}}body")) for d in docs), f"text mismatch in {path}"
        # manifest + spine entries for the new parts
        item_id = re.search(r'\bid="([^"]+)"', tag).group(1)
        extra_items = "".join(
            f'\n    <item href="{posixpath.join(posixpath.dirname(href), quote(n))}" id="{item_id}_p{i}" '
            f'media-type="application/xhtml+xml"/>' for i, n in enumerate(names[1:], 1))
        opf = opf.replace(tag, tag + extra_items, 1)
        ref = re.search(rf'<itemref\b[^>]*idref="{re.escape(item_id)}"[^>]*/>', opf).group(0)
        opf = opf.replace(ref, ref + "".join(f'\n    <itemref idref="{item_id}_p{i}"/>' for i in range(1, len(names))), 1)
        print(f"  {path}: {len(files[path])} B -> {len(names)} parts")

    if not renamed:
        return None
    files[opf_path] = opf.encode()
    for p, d in new_files.items():
        files[p] = b'<?xml version="1.0" encoding="utf-8"?>\n' + ET.tostring(d, encoding="utf-8", xml_declaration=False)

    # rewrite links: "<...>/orig.xhtml#id" anywhere, and bare "#id" inside the parts themselves
    def fix_links(path, data):
        here = posixpath.dirname(path)

        def sub(m):
            attr, target, frag = m.group(1), m.group(2), m.group(3)
            tpath = posixpath.normpath(posixpath.join(here, unquote(target))) if target else None
            if target == "" and path in new_files:  # in-part fragment link
                orig = next(o for o, ns in renamed.items() if posixpath.basename(path) in ns
                            and posixpath.dirname(o) == here)
                home = id_home.get((orig, frag))
                if home and home != posixpath.basename(path):
                    return f'{attr}="{quote(home)}#{frag}"'
            elif tpath in renamed and frag and (tpath, frag) in id_home:
                return f'{attr}="{posixpath.join(posixpath.dirname(target), quote(id_home[(tpath, frag)]))}#{frag}"'
            return m.group(0)
        return re.sub(r'\b(href|src)="([^"#]*)#([^"]+)"', sub, data)

    for p in list(files):
        if p.endswith((".xhtml", ".html", ".htm", ".ncx")):
            files[p] = fix_links(p, files[p].decode("utf-8")).encode("utf-8")

    # self-check: every fragment link into a split file resolves
    all_ids = {p: ids(ET.fromstring(files[p])) for p in new_files}
    for p in files:
        if not p.endswith((".xhtml", ".html", ".htm", ".ncx")):
            continue
        for target, frag in re.findall(r'\b(?:href|src)="([^"#]*)#([^"]+)"', files[p].decode("utf-8")):
            tpath = posixpath.normpath(posixpath.join(posixpath.dirname(p), unquote(target))) if target else p
            if tpath in all_ids:
                assert frag in all_ids[tpath], f"broken link {p} -> {target}#{frag}"

    out = os.path.join(out_dir, os.path.basename(src))
    with zipfile.ZipFile(out, "w") as z:
        z.writestr(zipfile.ZipInfo("mimetype"), files.pop("mimetype"), compress_type=zipfile.ZIP_STORED)
        for n, data in files.items():
            z.writestr(n, data, compress_type=zipfile.ZIP_DEFLATED)
    return out


if __name__ == "__main__":
    out_dir, books = sys.argv[1], sys.argv[2:]
    os.makedirs(out_dir, exist_ok=True)
    for b in books:
        print(b)
        r = process(b, out_dir)
        if not r:  # nothing to split: pass the book through byte-for-byte so OUT_DIR always gets the X3 copy
            r = os.path.join(out_dir, os.path.basename(b))
            if not (os.path.exists(r) and os.path.samefile(b, r)):
                shutil.copyfile(b, r)
            print("  no chapter over limit, copied unchanged")
        print(f"  -> {r}")
