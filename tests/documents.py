#!/usr/bin/env python3
"""documents.py DIR: writes a PDF, the same with the password "sesame", a book and a comic, and damaged ones of each."""
import hashlib, pathlib, struct, sys, zipfile, zlib

out = pathlib.Path(sys.argv[1])

def png(w, h, colour, mark=None):
    rows = b""
    for y in range(h):
        row = b"".join(bytes((0, 0, 0)) if mark and abs(x - w // 2) < 6 * mark and abs(y - h // 2) < 20 else bytes(colour) for x in range(w))
        rows += b"\0" + row
    part = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    return b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b"")

def rc4(key, data):
    s, j, res = list(range(256)), 0, bytearray()
    for i in range(256): j = (j + s[i] + key[i % len(key)]) % 256; s[i], s[j] = s[j], s[i]
    i = j = 0
    for c in data:
        i = (i + 1) % 256; j = (j + s[i]) % 256; s[i], s[j] = s[j], s[i]
        res.append(c ^ s[(s[i] + s[j]) % 256])
    return bytes(res)

def pdf(password=None):
    texts = [["A Guide to Trees", "The first page tells of oaks and beeches.", "See the birch on page three.", "More on the web."],
             ["Oaks", "An oak can grow for a thousand years.", "The word birch is here as well."],
             ["Birches", "The birch has a white bark.", "A birch, and another birch."],
             ["Map"], ["Index", "birch 2, 3", "oak 1, 2"]]
    objs = {1: b"<</Type/Catalog/Pages 2 0 R/Outlines 4 0 R>>", 3: b"<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding/WinAnsiEncoding>>"}
    kids = [10 + 2 * i for i in range(len(texts))]
    objs[2] = ("<</Type/Pages/Count %d/Kids[%s]>>" % (len(kids), " ".join(f"{k} 0 R" for k in kids))).encode()
    line = lambda y: 720 - y * 60
    for i, t in enumerate(texts):
        body = b"".join(b"BT /F1 %d Tf 72 %d Td (%s) Tj ET\n" % (28 if n == 0 else 16, line(n), s.encode("cp1252")) for n, s in enumerate(t))
        box = "0 0 792 612" if i == 3 else "0 0 612 792"
        extra = ""
        if i == 0: extra = f"/Annots[<</Type/Annot/Subtype/Link/Border[0 0 0]/Rect[70 {line(2) - 6} 300 {line(2) + 16}]/Dest[{kids[2]} 0 R/XYZ 0 792 0]>> <</Type/Annot/Subtype/Link/Border[0 0 0]/Rect[70 {line(3) - 6} 300 {line(3) + 16}]/A<</S/URI/URI {{}}>>>>]"
        objs[kids[i]] = (f"<</Type/Page/Parent 2 0 R/MediaBox[{box}]/Resources<</Font<</F1 3 0 R>>>>/Contents {kids[i] + 1} 0 R{extra}>>".encode(), b"https://example.org/trees")
        objs[kids[i] + 1] = body
    marks = [("Oaks", 1, 6, None, 0), ("Birches", 2, None, 5, 7), ("The map", 3, None, None, 0)]
    objs[4] = b"<</Type/Outlines/First 5 0 R/Last 6 0 R/Count 2>>"
    objs[5] = (b"<</Title {}/Parent 4 0 R/Next 6 0 R/Dest[%d 0 R/Fit]>>" % kids[1], b"Oaks")
    objs[6] = (b"<</Title {}/Parent 4 0 R/Prev 5 0 R/First 7 0 R/Last 7 0 R/Count 1/Dest[%d 0 R/Fit]>>" % kids[2], b"Birches")
    objs[7] = (b"<</Title {}/Parent 6 0 R/Dest[%d 0 R/Fit]>>" % kids[3], b"The map")
    ident, key, trailer = b"0123456789abcdef", None, b""
    if password:
        pad = bytes.fromhex("28BF4E5E4E758A4164004E56FFFA01082E2E00B6D0683E802F0CA9FE6453697A")
        full = (password.encode() + pad)[:32]
        o = rc4(hashlib.md5(full).digest()[:5], full)
        key = hashlib.md5(full + o + struct.pack("<i", -4) + ident).digest()[:5]
        objs[8] = b"<</Filter/Standard/V 1/R 2/P -4/O<%s>/U<%s>>>" % (o.hex().encode(), rc4(key, pad).hex().encode())
        trailer = b"/Encrypt 8 0 R"
    def hide(n, d): return rc4(hashlib.md5(key + struct.pack("<I", n)[:3] + b"\0\0").digest()[:10], d) if key else d
    data, places = b"%PDF-1.4\n", {}
    for n in sorted(objs):
        v = objs[n]; places[n] = len(data)
        if isinstance(v, tuple): v = v[0].replace(b"{}", b"<" + hide(n, v[1]).hex().encode() + b">")
        elif n >= 10: v = hide(n, v); v = b"<</Length %d>>stream\n" % len(v) + v + b"\nendstream"
        data += b"%d 0 obj\n" % n + v + b"\nendobj\n"
    at = len(data); top = max(objs) + 1
    data += b"xref\n0 %d\n0000000000 65535 f \n" % top + b"".join(b"%010d 00000 n \n" % places[n] if n in places else b"0000000000 65535 f \n" for n in range(1, top))
    return data + b"trailer<</Size %d/Root 1 0 R/ID[<%s><%s>]%s>>\nstartxref\n%d\n%%%%EOF\n" % (top, ident.hex().encode(), ident.hex().encode(), trailer, at)

def book(name, broken=False):
    page = lambda title, body: f'<?xml version="1.0"?><html xmlns="http://www.w3.org/1999/xhtml"><head><title>{title}</title><link rel="stylesheet" href="../look.css"/></head><body>{body}</body></html>'
    many = "".join(f"<p>Paragraph {n} of the long walk, with <b>bold</b> and <i>slanted</i> words that fill a line or two of the page.</p>" for n in range(1, 60))
    with zipfile.ZipFile(out / name, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("mimetype", "application/epub+zip", zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml", '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OPS/book.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        if broken: return
        z.writestr("OPS/book.opf", '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>The Long Walk</dc:title><dc:language>en</dc:language></metadata><manifest><item id="n" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/><item id="a" href="text/one.xhtml" media-type="application/xhtml+xml"/><item id="b" href="text/two%20b.xhtml" media-type="application/xhtml+xml"/><item id="c" href="text/gone.xhtml" media-type="application/xhtml+xml"/><item id="p" href="tree.png" media-type="image/png"/><item id="s" href="look.css" media-type="text/css"/></manifest><spine><itemref idref="a"/><itemref idref="c"/><itemref idref="b"/></spine></package>')
        z.writestr("OPS/nav.xhtml", page("Contents", '<nav xmlns:epub="http://www.idpf.org/2007/ops" epub:type="toc"><ol><li><a href="text/one.xhtml">Setting out</a></li><li><a href="text/two%20b.xhtml">Coming home</a><ol><li><a href="text/two%20b.xhtml#end">The last word</a></li></ol></li></ol></nav>'))
        z.writestr("OPS/look.css", "h1 { text-align: center } .red { color: #b00 }")
        z.writestr("OPS/text/one.xhtml", page("One", f'<h1>Setting out</h1><p class="red">It began with a tree &amp; a caf\u00e9. Jump to <a href="two%20b.xhtml#end">the last word</a>.</p><img src="../tree.png" alt="A tree"/><ul><li>Bread</li><li>Cheese</li></ul>{many}'))
        z.writestr("OPS/text/two b.xhtml", page("Two", f'<h1>Coming home</h1>{many}<p id="end">And that was the lantern.</p>'))
        z.writestr("OPS/tree.png", png(120, 80, (40, 140, 60)))

def comic(name, broken=False):
    with zipfile.ZipFile(out / name, "w") as z:
        z.writestr("ComicInfo.xml", "<?xml version='1.0'?><ComicInfo><Title>Ink</Title><Manga>YesAndRightToLeft</Manga></ComicInfo>")
        if broken: return
        for n in (10, 9, 2, 1, 3, 4, 5, 6, 7, 8):
            z.writestr(f"Ink/page {n}.png", b"\x89PNG no more" if n == 5 else png(600 if n == 4 else 300, 420, (250 - 20 * n, 120 + 10 * n, 60 + 15 * n), n))
        z.writestr("__MACOSX/Ink/._page 1.png", b"junk"); z.writestr("notes.txt", "not a page")

plain = pdf()
(out / "trees.pdf").write_bytes(plain)
(out / "locked.pdf").write_bytes(pdf("sesame"))
(out / "broken.pdf").write_bytes(b"%PDF-1.4\n" + plain[2000:2300])
(out / "notes.txt").write_text("only text")
book("walk.epub"); book("broken.epub", True); comic("ink.cbz"); comic("broken.cbz", True)
(out / "cut.cbz").write_bytes((out / "ink.cbz").read_bytes()[:300])
