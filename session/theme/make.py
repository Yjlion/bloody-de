#!/usr/bin/env python3
"""Draws the icon theme and the sources of the cursor theme and the boot screen: make.py ICONS CURSORS BOOT

ICONS becomes an icon theme folder (usually .../icons/Bloody). CURSORS gets one SVG per picture and
`list`, from which lib/theme makes the cursor files. BOOT gets the pictures for Plymouth. Everything in the accent uses only the four
colours below, so lib/theme can put others in their place."""
import math, os, pathlib, re, shutil, sys

BASE, LIGHT, DARK, PALE = "#b3121d", "#c4464f", "#7a0c14", "#f3d9db"   # the same as in lib/theme/theme.blood
ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
icons, cursors, boot = (pathlib.Path(a) for a in sys.argv[1:4])
for d in (icons, cursors, boot):
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)

# ---- Icons, on a 64 by 64 grid ----
def grad(a, b, id="g"): return f'<linearGradient id="{id}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{a}"/><stop offset="1" stop-color="{b}"/></linearGradient>'
def svg(body, defs="", size=64): return f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 {size} {size}">' + (f"<defs>{defs}</defs>" if defs else "") + body + "</svg>\n"
def rect(x, y, w, h, r=0, fill="#fff", more=""): return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}"{" " + more if more else ""}/>'
def path(d, fill="none", stroke="", w=3, more=""): return f'<path d="{d}" fill="{fill}"' + (f' stroke="{stroke}" stroke-width="{w}" stroke-linecap="round" stroke-linejoin="round"' if stroke else "") + (" " + more if more else "") + "/>"
def circle(x, y, r, fill="#fff", more=""): return f'<circle cx="{x}" cy="{y}" r="{r}" fill="{fill}"{" " + more if more else ""}/>'
def ring(x, y, r, stroke, w=3): return f'<circle cx="{x}" cy="{y}" r="{r}" fill="none" stroke="{stroke}" stroke-width="{w}"/>'

def put(where, name, text, also=""):
    d = icons / where
    d.mkdir(parents=True, exist_ok=True)
    (d / f"{name}.svg").write_text(text)
    for other in also.split():
        assert not (d / f"{other}.svg").exists(), f"{other} twice"
        (d / f"{other}.svg").symlink_to(f"{name}.svg")

# Folders: a back in the dark shade, a front in the accent, and a mark on it.
def folder(mark=""):
    return svg(path("M6 17 a5 5 0 0 1 5 -5 h13 a5 5 0 0 1 3.6 1.500 l4.400 4.500 h21 a5 5 0 0 1 5 5 v24 h-52 z", DARK) + rect(10, 20, 44, 20, 3, "#ffffff", 'fill-opacity="0.85"') + rect(6, 25, 52, 29, 5, "url(#g)") + mark, grad(LIGHT, BASE))
def on_front(d, w=3): return path(d, "none", PALE, w)
put("places", "folder", folder(), "inode-directory gtk-directory folder-new folder-drag-accept")
put("places", "folder-open", svg(path("M6 17 a5 5 0 0 1 5 -5 h13 a5 5 0 0 1 3.600 1.500 l4.400 4.500 h19 a5 5 0 0 1 5 5 v26 h-46 z", DARK) + rect(12, 21, 40, 20, 3, "#ffffff", 'fill-opacity="0.85"') + path("M15 28 h43 a3 3 0 0 1 3 4 l-5 18 a5 5 0 0 1 -5 4 h-41 a4 4 0 0 1 -4 -5 l5 -17 a5 5 0 0 1 4 -4 z", "url(#g)"), grad(LIGHT, BASE)))
put("places", "folder-documents", folder(on_front("M24 34 h16 M24 40 h16 M24 46 h10")))
put("places", "folder-download", folder(on_front("M32 32 v14 M26 41 l6 6 l6 -6")), "folder-downloads")
put("places", "folder-music", folder(on_front("M28 46 v-13 l10 -2 v13") + circle(25.5, 46, 3, PALE) + circle(35.5, 44, 3, PALE)))
put("places", "folder-pictures", folder(on_front("M21 47 l8 -9 l5 5 l4 -4 l6 8 z") + circle(39, 34, 2.5, PALE)), "folder-images")
put("places", "folder-videos", folder(path("M27 32 l13 7.500 l-13 7.500 z", PALE)), "folder-video")
put("places", "folder-publicshare", folder(circle(32, 35, 3.5, PALE) + on_front("M24 48 c0 -9 16 -9 16 0")), "folder-public")
put("places", "folder-templates", folder(on_front("M25 33 h14 v14 h-14 z M25 39 h14 M31 39 v8")))
put("places", "folder-remote", folder(ring(32, 40, 8, PALE, 2.5) + on_front("M24 40 h16 M32 32 c-5 5 -5 11 0 16 M32 32 c5 5 5 11 0 16", 2.5)), "folder-network network-workgroup")
put("places", "user-desktop", folder(on_front("M22 33 h20 v11 h-20 z M32 44 v4 M27 48 h10")), "folder-desktop")
put("places", "user-home", svg(path("M32 8 L58 32 h-6 v20 a4 4 0 0 1 -4 4 h-32 a4 4 0 0 1 -4 -4 v-20 h-6 z", "url(#g)") + rect(26, 36, 12, 20, 2, PALE), grad(LIGHT, DARK)), "folder-home go-home")
put("places", "user-bookmarks", svg(path("M16 8 h32 a3 3 0 0 1 3 3 v46 l-19 -12 l-19 12 v-46 a3 3 0 0 1 3 -3 z", "url(#g)"), grad(LIGHT, DARK)), "folder-bookmark bookmark-new")
def trash(full):
    body = (path("M18 20 l6 -10 l8 7 l9 -8 l6 11 z", "#dfe3ea") if full else "") + path("M14 20 h36 l-3.500 34 a4 4 0 0 1 -4 3.600 h-21 a4 4 0 0 1 -4 -3.600 z", "url(#g)") + rect(11, 16, 42, 6, 3, BASE) + path("M25 29 l1.500 20 M32 29 v20 M39 29 l-1.500 20", "none", "#fff", 3, 'stroke-opacity="0.5"')
    return svg(body + ("" if full else rect(25, 11, 14, 6, 3, BASE)), grad("#7c8698", "#4a5365"))
put("places", "user-trash", trash(False), "edit-delete")
put("places", "user-trash-full", trash(True))
server = svg(rect(10, 10, 44, 19, 4, "url(#g)") + rect(10, 34, 44, 19, 4, "url(#g)") + circle(19, 19.5, 3, LIGHT) + circle(19, 43.5, 3, LIGHT) + path("M30 19.500 h16 M30 43.500 h16", "none", "#fff", 3, 'stroke-opacity="0.5"'), grad("#7c8698", "#4a5365"))
put("places", "network-server", server, "server")

# Files: a white sheet with a folded corner; the kind in the accent or in a colour of its own.
def sheet(mark, tag=""):
    return svg(path("M14 6 h24 l14 14 v34 a4 4 0 0 1 -4 4 h-34 a4 4 0 0 1 -4 -4 v-44 a4 4 0 0 1 4 -4 z", "url(#g)") + path("M38 6 l14 14 h-10 a4 4 0 0 1 -4 -4 z", "#b9c0cc") + mark + (rect(6, 40, 30, 13, 3, tag) if tag else ""), grad("#ffffff", "#e6e9ef"))
def lines(ys, c="#9aa3b2"): return path(" ".join(f"M18 {y} h{w}" for y, w in ys), "none", c, 3)
GREY = "#6d7688"
put("mimetypes", "text-x-generic", sheet(lines([(24, 16), (31, 26), (38, 26), (45, 18)])), "text-plain text-x-preview text-x-log text-x-readme ascii txt")
put("mimetypes", "text-x-script", sheet(path("M26 28 l-7 8 l7 8 M36 28 l7 8 l-7 8", "none", BASE, 3.5)), "text-x-csrc text-x-chdr text-x-python application-x-shellscript application-json application-xml text-xml text-css text-x-makefile application-javascript application-toml application-yaml text-x-patch application-x-php text-rust")
put("mimetypes", "text-html", sheet(ring(31, 37, 11, BASE) + path("M20 37 h22 M31 26 c-7 7 -7 15 0 22 M31 26 c7 7 7 15 0 22", "none", BASE, 2.5)), "application-xhtml+xml text-uri-list")
put("mimetypes", "text-markdown", sheet(path("M17 44 v-14 l6 7 l6 -7 v14 M40 30 v13 M35 39 l5 5 l5 -5", "none", GREY, 3)))
put("mimetypes", "application-pdf", sheet(path("M19 46 c8 -4 13 -14 12 -21 c-1 -3 -4 -1 -3 3 c2 8 8 14 16 13 c3 -1 1 -4 -3 -4 c-8 0 -16 2 -22 5 c-4 3 -3 6 0 4 z", "none", BASE, 2.8)), "application-postscript image-vnd.djvu")
put("mimetypes", "application-epub+zip", sheet(path("M31 30 c-4 -3 -9 -3 -13 -2 v17 c4 -1 9 -1 13 2 c4 -3 9 -3 13 -2 v-17 c-4 -1 -9 -1 -13 2 z M31 30 v17", "none", BASE, 2.8)), "application-x-mobipocket-ebook")
put("mimetypes", "application-vnd.comicbook+zip", sheet(path("M18 27 h11 v9 h-11 z M34 27 h10 v20 h-10 z M18 41 h11 v6 h-11 z", "none", BASE, 2.8)), "application-x-cbz application-x-cbr application-vnd.comicbook-rar")
put("mimetypes", "image-x-generic", sheet(path("M16 48 l10 -13 l7 8 l5 -6 l8 11 z", BASE) + circle(37, 29, 4, "#e8a53a")), "image-png image-jpeg image-gif image-svg+xml image-webp image-bmp image-tiff image")
put("mimetypes", "audio-x-generic", sheet(path("M26 46 v-18 l14 -3 v18", "none", BASE, 3.5) + circle(22.5, 46, 4.5, BASE) + circle(36.5, 43, 4.5, BASE)), "audio-mpeg audio-flac audio-x-vorbis+ogg audio-x-wav audio application-ogg audio-x-mpegurl")
put("mimetypes", "video-x-generic", sheet(path("M22 27 l20 11 l-20 11 z", BASE)), "video-mp4 video-x-matroska video-webm video")
put("mimetypes", "font-x-generic", sheet(path("M20 47 l11 -23 l11 23 M24.500 39 h13", "none", BASE, 3.5)), "application-x-font-ttf font-ttf font-otf font")
put("mimetypes", "x-office-document", sheet(lines([(25, 14), (32, 26), (39, 26), (46, 20)], "#3a76c4")), "application-msword application-vnd.oasis.opendocument.text application-vnd.openxmlformats-officedocument.wordprocessingml.document application-rtf")
put("mimetypes", "x-office-spreadsheet", sheet(path("M17 28 h28 v20 h-28 z M17 35 h28 M17 41.500 h28 M27 28 v20 M36 28 v20", "none", "#2f8f4e", 2.6)), "application-vnd.ms-excel application-vnd.oasis.opendocument.spreadsheet application-vnd.openxmlformats-officedocument.spreadsheetml.sheet text-csv")
put("mimetypes", "x-office-presentation", sheet(path("M17 28 h28 v17 h-28 z M31 45 v5", "none", "#d9731f", 2.8) + rect(22, 36, 4, 6, 1, "#d9731f") + rect(29, 32, 4, 10, 1, "#d9731f") + rect(36, 34, 4, 8, 1, "#d9731f")), "application-vnd.ms-powerpoint application-vnd.oasis.opendocument.presentation application-vnd.openxmlformats-officedocument.presentationml.presentation")
put("mimetypes", "application-x-executable", sheet(ring(31, 37, 7, BASE, 4) + path("M31 24 v4 M31 46 v4 M18 37 h4 M40 37 h4 M22 28 l2.500 2.500 M37.500 43.500 l2.500 2.500 M22 46 l2.500 -2.500 M37.500 30.500 l2.500 -2.500", "none", BASE, 3.5)), "application-x-sharedlib application-x-object application-x-desktop application-vnd.appimage application-x-iso9660-appimage")
put("mimetypes", "application-certificate", sheet(ring(31, 32, 7, BASE) + path("M27 38 l-3 11 l7 -4 l7 4 l-3 -11", BASE)), "application-pgp-keys application-pgp-signature application-pgp-encrypted application-x-x509-ca-cert")
put("mimetypes", "application-x-cd-image", sheet(circle(31, 37, 12, BASE) + circle(31, 37, 4, "#eef0f4")), "application-x-iso9660-image application-vnd.efi.iso application-x-raw-disk-image")
put("mimetypes", "application-octet-stream", sheet(path("M24 30 c0 -9 14 -9 14 0 c0 5 -7 5 -7 11", "none", GREY, 3.5) + circle(31, 47.5, 2.3, GREY)), "unknown application-x-zerosize")
box = svg(path("M32 6 L56 17 v28 L32 58 L8 45 v-28 z", "url(#g)") + path("M8 17 L32 29 L56 17 L32 6 z", LIGHT) + path("M32 29 v29", "none", DARK, 2.5) + path("M20 11.500 L44 23 v9", "none", PALE, 4), grad(BASE, DARK))
put("mimetypes", "package-x-generic", box, "application-zip application-x-tar application-x-compressed-tar application-x-xz-compressed-tar application-x-bzip-compressed-tar application-x-zstd-compressed-tar application-x-7z-compressed application-vnd.rar application-x-rar application-gzip application-x-archive application-x-deb application-vnd.debian.binary-package application-x-rpm application-x-java-archive application-zstd application-x-xz application-vnd.flatpak application-vnd.flatpak.ref")

# Devices: grey cases with the accent on them.
case = grad("#8a94a6", "#525c6f")
def dev(body): return svg(body, case)
screen = rect(5, 9, 54, 36, 5, "url(#g)") + rect(9, 13, 46, 28, 2, "url(#s)")
put("devices", "computer", svg(screen + path("M26 45 h12 l2 8 h-16 z", "#6d7688") + rect(18, 52, 28, 4, 2, "#525c6f"), case + grad(LIGHT, DARK, "s")), "video-display display")
put("devices", "computer-laptop", svg(rect(11, 12, 42, 30, 4, "url(#g)") + rect(15, 16, 34, 22, 2, "url(#s)") + path("M5 44 h54 l-3 7 h-48 z", "#6d7688"), case + grad(LIGHT, DARK, "s")))
put("devices", "drive-harddisk", dev(rect(10, 8, 44, 48, 6, "url(#g)") + circle(32, 27, 13, "#dfe3ea") + circle(32, 27, 4, BASE) + path("M44 46 L34 30", "none", "#3a4252", 3.5) + circle(17, 49, 2.2, LIGHT)), "drive-multidisk drive-harddisk-system drive-harddisk-solidstate")
put("devices", "drive-removable-media", dev(rect(20, 22, 24, 34, 5, "url(#g)") + rect(24, 8, 16, 15, 2, "#c6ccd7") + rect(28, 12, 3, 5, 0.5, "#525c6f") + rect(33, 12, 3, 5, 0.5, "#525c6f") + rect(26, 32, 12, 14, 2, BASE)), "drive-harddisk-usb media-removable drive-harddisk-removable media-flash-usb")
put("devices", "media-flash", dev(path("M18 8 h22 l8 9 v35 a4 4 0 0 1 -4 4 h-26 a4 4 0 0 1 -4 -4 v-40 a4 4 0 0 1 4 -4 z", "url(#g)") + path("M22 13 v8 M28 13 v8 M34 13 v8", "none", "#e8c66a", 3.5) + rect(20, 32, 22, 17, 2, BASE)), "media-flash-sd-mmc media-flash-memory-stick")
put("devices", "drive-optical", dev(circle(32, 32, 25, "#c6ccd7") + circle(32, 32, 25, BASE, 'fill-opacity="0.25"') + path("M32 7 a25 25 0 0 1 24 18 l-16 4.500 a8.500 8.500 0 0 0 -8 -6 z", "#ffffff", more='fill-opacity="0.55"') + circle(32, 32, 9, BASE) + circle(32, 32, 4, "#fff")), "media-optical media-optical-dvd media-optical-audio")
put("devices", "printer", dev(rect(17, 8, 30, 16, 2, "#fff") + rect(7, 22, 50, 24, 6, "url(#g)") + rect(17, 37, 30, 19, 2, "#fff") + path("M22 43 h20 M22 49 h14", "none", "#9aa3b2", 2.5) + circle(48, 30, 2.5, LIGHT)), "printer-network")
put("devices", "phone", dev(rect(17, 5, 30, 54, 6, "url(#g)") + rect(20, 11, 24, 39, 1, BASE) + circle(32, 54.5, 2, "#dfe3ea")), "multimedia-player smartphone")
put("devices", "camera-photo", dev(path("M22 16 l4 -6 h12 l4 6 h11 a5 5 0 0 1 5 5 v28 a5 5 0 0 1 -5 5 h-42 a5 5 0 0 1 -5 -5 v-28 a5 5 0 0 1 5 -5 z", "url(#g)") + circle(32, 34, 12, "#dfe3ea") + circle(32, 34, 8.5, BASE)))
put("devices", "camera-web", dev(circle(32, 27, 20, "url(#g)") + circle(32, 27, 11, "#dfe3ea") + circle(32, 27, 7, BASE) + path("M20 56 h24 l-4 -8 h-16 z", "#6d7688")), "camera-video")
put("devices", "audio-speakers", dev(rect(16, 6, 32, 52, 5, "url(#g)") + circle(32, 20, 6, "#dfe3ea") + circle(32, 41, 11, "#dfe3ea") + circle(32, 41, 6, BASE)), "audio-card")
put("devices", "audio-headphones", svg(path("M12 40 v-6 a20 20 0 0 1 40 0 v6", "none", "#6d7688", 5) + rect(7, 36, 13, 20, 5, BASE) + rect(44, 36, 13, 20, 5, BASE)), "audio-headset")
put("devices", "audio-input-microphone", dev(rect(23, 5, 18, 32, 9, BASE) + path("M15 28 a17 17 0 0 0 34 0 M32 46 v9 M22 57 h20", "none", "#6d7688", 4.5)))
put("devices", "input-keyboard", dev(rect(4, 17, 56, 30, 5, "url(#g)") + "".join(rect(9 + 8 * i, y, 6, 5, 1.2, "#fff" if (i, y) != (5, 30) else LIGHT) for y in (22, 30) for i in range(6)) + rect(18, 38, 28, 5, 1.2, "#fff")))
put("devices", "input-mouse", dev(rect(18, 7, 28, 50, 14, "url(#g)") + rect(29.5, 14, 5, 12, 2.5, BASE)), "input-touchpad")
put("devices", "input-gaming", dev(path("M18 18 h28 c9 0 14 16 14 26 c0 7 -8 8 -12 2 l-4 -6 h-24 l-4 6 c-4 6 -12 5 -12 -2 c0 -10 5 -26 14 -26 z", "url(#g)") + path("M20 24 v10 M15 29 h10", "none", "#fff", 3.5) + circle(41, 32, 3, LIGHT) + circle(47, 26, 3, LIGHT)))
put("devices", "network-wired", svg(path("M32 24 v12 M16 42 v-6 h32 v6", "none", "#6d7688", 3.5) + rect(22, 8, 20, 17, 3, BASE) + rect(6, 41, 20, 15, 3, "url(#g)") + rect(38, 41, 20, 15, 3, "url(#g)"), case))
put("devices", "network-wireless", svg(path("M8 27 c13 -14 35 -14 48 0 M17 36 c8 -9 22 -9 30 0", "none", "#6d7688", 5) + circle(32, 48, 6, BASE)))
put("devices", "battery", dev(rect(17, 11, 30, 47, 5, "url(#g)") + rect(26, 6, 12, 6, 2, "#6d7688") + rect(21, 29, 22, 25, 2, BASE)))
put("devices", "processor", dev(path("M20 6 v52 M32 6 v52 M44 6 v52 M6 20 h52 M6 32 h52 M6 44 h52", "none", "#c9a44a", 3) + rect(12, 12, 40, 40, 5, "url(#g)") + rect(21, 21, 22, 22, 3, BASE)), "cpu")
put("devices", "media-memory", dev(path("M12 46 v6 M20 46 v6 M28 46 v6 M36 46 v6 M44 46 v6 M52 46 v6", "none", "#c9a44a", 3.5) + rect(5, 18, 54, 29, 4, "url(#g)") + rect(12, 25, 10, 14, 1.5, BASE) + rect(27, 25, 10, 14, 1.5, BASE) + rect(42, 25, 10, 14, 1.5, BASE)), "memory")
put("devices", "video-card", dev(rect(5, 16, 54, 30, 4, "url(#g)") + circle(22, 31, 10, "#3a4252") + circle(43, 31, 10, "#3a4252") + "".join(path(f"M{x} 31 l0 -8 M{x} 31 l7 4 M{x} 31 l-7 4", "none", LIGHT, 3) for x in (22, 43)) + path("M14 46 v6 h24 v-6", "#c9a44a")))

# Messages.
put("status", "dialog-information", svg(circle(32, 32, 26, "url(#g)") + circle(32, 20, 3.8) + rect(28.5, 28, 7, 19, 3.5), grad("#5b8def", "#2b4fa8")), "info")
put("status", "dialog-question", svg(circle(32, 32, 26, "url(#g)") + path("M23 25 c0 -12 18 -12 18 0 c0 7 -9 7 -9 14", "none", "#fff", 5.5) + circle(32, 47.5, 3.6), grad("#5b8def", "#2b4fa8")), "help-contents help-browser help-about system-help")
put("status", "dialog-warning", svg(path("M32 8 L59 55 h-54 z", "url(#g)", "#e09b17", 5) + rect(29, 24, 6, 17, 3, "#3a2a00") + circle(32, 48, 3.5, "#3a2a00"), grad("#ffd15c", "#e09b17")), "software-update-urgent")
put("status", "dialog-error", svg(path("M22 6 h20 l16 16 v20 l-16 16 h-20 l-16 -16 v-20 z", "url(#g)") + path("M22 22 l20 20 M42 22 l-20 20", "none", "#fff", 6), grad("#e5484d", "#a3151c")), "process-stop emblem-unreadable")
lock = path("M20 30 v-8 a12 12 0 0 1 24 0 v8", "none", "#6d7688", 6) + rect(12, 28, 40, 30, 6, "url(#g)") + circle(32, 40, 4.5, PALE) + rect(30, 41, 4, 9, 2, PALE)
put("status", "dialog-password", svg(lock, grad(LIGHT, DARK)), "security-high changes-prevent system-lock-screen emblem-locked")
put("status", "security-medium", svg(path("M32 5 L56 14 v18 c0 14 -11 22 -24 27 c-13 -5 -24 -13 -24 -27 v-18 z", "url(#g)") + path("M21 32 l8 8 l15 -16", "none", "#fff", 5), grad(LIGHT, DARK)), "security-low")
put("status", "starred", svg(path("M32 6 L40 24 L59 26 L45 39 L49 58 L32 48 L15 58 L19 39 L5 26 L24 24 z", "url(#g)"), grad(LIGHT, BASE)), "emblem-favorite emblem-default")
put("status", "user-available", svg(circle(32, 22, 13, "url(#g)") + path("M8 58 c0 -28 48 -28 48 0 z", "url(#g)"), grad(LIGHT, DARK)), "avatar-default user-info system-users")
put("status", "image-missing", sheet(path("M22 28 l18 18 M40 28 l-18 18", "none", GREY, 3.5)), "image-loading")

# Programs: our own on rounded tiles; the names other programs ask for lead to them.
def tile(a, b, body): return svg(rect(4, 4, 56, 56, 13, "url(#g)") + body, grad(a, b))
ours = {
    "player": tile("#5b4a8c", "#2e2452", circle(32, 32, 19, "#fff", 'fill-opacity="0.95"') + path("M27 22 l15 10 l-15 10 z", BASE)),
    "web": tile("#4a90d9", "#1d4f91", ring(32, 32, 17, "#fff", 3.5) + path("M15 32 h34 M32 15 c-11 10 -11 24 0 34 M32 15 c11 10 11 24 0 34", "none", "#fff", 3)),
    "characters": tile("#3fae7c", "#1b6b52", path("M15 44 l8.500 -24 l8.500 24 M18 36 h11", "none", "#fff", 4) + path("M39 24 h12 M45 20 v4 M49.500 24 c-1 9 -6 15 -11 18 M41 30 c2 6 6 10 10 12", "none", "#d6f5e6", 3)),
    "documents": tile(LIGHT, DARK, path("M18 12 h19 l9 9 v31 h-28 z", "#fff") + path("M37 12 l9 9 h-9 z", "#c9ced8") + path("M23 29 h18 M23 36 h18 M23 43 h11", "none", BASE, 3)),
    "archive": tile("#c89a4f", "#835a1f", rect(14, 20, 36, 30, 3, "#fff") + rect(11, 14, 42, 9, 3, "#f5e6cc") + path("M32 23 v4 M32 30 v4", "none", "#835a1f", 4) + rect(27, 36, 10, 8, 2, "#835a1f")),
    "hardware": tile("#6b7689", "#333b4a", path("M24 12 v40 M32 12 v40 M40 12 v40 M12 24 h40 M12 32 h40 M12 40 h40", "none", "#e8c66a", 2.8) + rect(18, 18, 28, 28, 4, "#fff") + rect(25, 25, 14, 14, 2, BASE)),
    "passwords": tile("#4c5568", "#232936", circle(24, 32, 10, "none", 'stroke="#fff" stroke-width="5"') + path("M34 32 h18 M46 32 v8 M52 32 v6", "none", "#fff", 5) + circle(24, 32, 3, LIGHT)),
}
for name, text in ours.items(): put("apps", f"bloody-{name}", text)
for f in sorted((ROOT / "session/icons").glob("*.svg")):
    if not (icons / "apps" / f.name).exists(): put("apps", f.stem, f.read_text())
for name, others in {
    "web": "web-browser internet-web-browser applications-internet", "files": "system-file-manager file-manager", "terminal": "utilities-terminal terminal xterm",
    "edit": "accessories-text-editor text-editor", "calc": "accessories-calculator calc", "characters": "accessories-character-map character-map",
    "settings": "preferences-system preferences-desktop system-settings applications-system", "player": "multimedia-video-player multimedia-audio-player applications-multimedia",
    "view": "image-viewer multimedia-photo-viewer applications-graphics", "documents": "document-viewer accessories-document-viewer applications-office", "archive": "utilities-file-archiver file-roller",
    "packages": "system-software-install system-software-update", "hardware": "utilities-system-monitor", "passwords": "password-manager seahorse", "keyboard": "input-keyboard-virtual",
}.items():
    for o in others.split(): (icons / "apps" / f"{o}.svg").symlink_to(f"bloody-{name}.svg")

# Symbols in one colour, from the drawings of lib/kit/icon.blood. Programs give them their own colour.
strokes = dict(re.findall(r'^\s+"([\w-]+)" => "([MLQCZAOD][^"]*)"$', (ROOT / "lib/kit/icon.blood").read_text(), re.M))
def symbol(name):
    out, dots, need = [], [], {"M": 2, "L": 2, "D": 2, "Q": 4, "C": 6, "A": 5, "O": 3, "Z": 0}
    for cmd, rest in re.findall(r"([MLQCZAOD])([^MLQCZAOD]*)", strokes[name]):
        n = [float(x) for x in rest.split()]
        assert len(n) == need[cmd], (name, cmd, n)
        # The path grid is 24, symbolic icons are 16.
        k = [round(x * 2 / 3, 3) for x in (n if cmd != "A" else n[:3])]
        if cmd in "MLQC": out.append(cmd + " ".join(f"{x:g}" for x in k))
        elif cmd == "Z": out.append("Z")
        elif cmd == "D": dots.append(f'<circle cx="{k[0]:g}" cy="{k[1]:g}" r="0.95" fill="#2e3436"/>')
        elif cmd == "O": out.append(f"M{k[0] - k[2]:g} {k[1]:g} a{k[2]:g} {k[2]:g} 0 1 0 {2 * k[2]:g} 0 a{k[2]:g} {k[2]:g} 0 1 0 {-2 * k[2]:g} 0")
        else:
            (x, y, r), (a, b) = k, n[3:]
            at = lambda d: f"{x + r * math.cos(math.radians(d)):.3f} {y + r * math.sin(math.radians(d)):.3f}"
            # An arc goes on from where the line is, as the program draws it.
            out.append(f"M{at(a)} A{r:g} {r:g} 0 {int(abs(b - a) > 180)} {int(b > a)} {at(b)}")
    return svg(path(" ".join(out), "none", "#2e3436", 1.3) + "".join(dots), size=16)
for name, others in {
    "apps": "view-app-grid", "search": "edit-find system-search", "close": "window-close", "minimize": "window-minimize", "maximize": "window-maximize", "back": "go-previous", "forward": "go-next",
    "up": "go-up", "down": "go-down", "chevron-up": "pan-up", "chevron-down": "pan-down", "chevron-left": "pan-start", "chevron-right": "pan-end", "plus": "list-add", "minus": "list-remove", "check": "object-select emblem-ok",
    "menu": "open-menu", "more": "view-more", "refresh": "view-refresh", "undo": "edit-undo", "redo": "edit-redo", "cut": "edit-cut", "copy": "edit-copy", "paste": "edit-paste", "trash": "user-trash edit-delete",
    "edit": "document-edit", "save": "document-save", "folder": "folder folder-documents", "folder-plus": "folder-new", "file": "text-x-generic document-new", "file-text": "x-office-document", "home": "user-home go-home", "desktop": "user-desktop computer video-display",
    "download": "folder-download", "music": "folder-music audio-x-generic", "picture": "folder-pictures image-x-generic", "video": "folder-videos video-x-generic camera-video", "settings": "emblem-system preferences-system",
    "sun": "display-brightness weather-clear", "moon": "weather-clear-night night-light", "volume-mute": "audio-volume-muted", "volume-0": "audio-volume-low", "volume-1": "audio-volume-medium", "volume-2": "audio-volume-high", "mic": "audio-input-microphone microphone-sensitivity-high", "mic-mute": "microphone-sensitivity-muted",
    "wifi-0": "network-wireless-signal-none", "wifi-1": "network-wireless-signal-weak", "wifi-2": "network-wireless-signal-ok", "wifi-3": "network-wireless network-wireless-signal-excellent", "wifi-off": "network-wireless-offline", "wired": "network-wired", "offline": "network-offline",
    "vpn": "network-vpn", "airplane": "airplane-mode", "bluetooth": "bluetooth bluetooth-active", "battery": "battery", "bolt": "battery-full-charging", "printer": "printer", "keyboard": "input-keyboard", "power": "system-shutdown", "restart": "system-reboot", "logout": "system-log-out",
    "lock": "system-lock-screen changes-prevent dialog-password", "user": "avatar-default system-users", "globe": "web-browser", "clock": "preferences-system-time document-open-recent", "calendar": "x-office-calendar", "info": "dialog-information help-about", "warning": "dialog-warning dialog-error",
    "eye": "view-reveal", "eye-off": "view-conceal", "terminal": "utilities-terminal", "calculator": "accessories-calculator", "grid": "view-grid", "list": "view-list", "zoom-in": "zoom-in", "zoom-out": "zoom-out", "zoom-fit": "zoom-fit-best view-fullscreen", "rotate-left": "object-rotate-left", "rotate-right": "object-rotate-right",
    "play": "media-playback-start", "pause": "media-playback-pause", "open": "document-open", "bell": "preferences-system-notifications", "backspace": "edit-clear", "access": "preferences-desktop-accessibility", "palette": "applications-graphics", "shield": "security-high", "eject": "media-eject", "drive": "drive-harddisk", "app": "application-x-executable", "speaker": "audio-speakers", "star": "starred",
}.items():
    first, *others = others.split()
    put("symbolic", f"{first}-symbolic", symbol(name), " ".join(f"{o}-symbolic" for o in others))

parts = {"places": "Places", "mimetypes": "MimeTypes", "devices": "Devices", "status": "Status", "apps": "Applications", "symbolic": "Actions"}
index = f"[Icon Theme]\nName=Bloody\nComment=Icons and cursors of the bloody-de desktop\nInherits=Adwaita,hicolor\nExample=folder\nDirectories={','.join(parts)}\n"
for d, context in parts.items():
    size = 16 if d == "symbolic" else 64
    index += f"\n[{d}]\nContext={context}\nSize={size}\nMinSize=8\nMaxSize=512\nType=Scalable\n"
(icons / "index.theme").write_text(index)

# ---- Cursors, on a 24 by 24 grid ----
listing = []
def cursor(name, x, y, body, also="", frames=None):
    for i, b in enumerate(frames or [body]): (cursors / f"{name}-{i}.svg").write_text(svg(b, size=24))
    listing.append(f"{name} {x:g} {y:g} {len(frames or [0])} {also}".strip())
# The accent with a white edge and a faint dark one around it, to be seen on any ground.
def solid(d): return path(d, "#000", "#000", 3.2, 'fill-opacity="0.25" stroke-opacity="0.25"') + path(d, "#fff", "#fff", 2.2) + path(d, BASE)
def line(d, w=2): return path(d, "none", "#000", w + 2.6, 'stroke-opacity="0.25"') + path(d, "none", "#fff", w + 1.8) + path(d, "none", BASE, w)
def small(d): return path(d, "none", "#fff", 1.6)
ARROW = "M4 3 L4 18.5 L8.2 14.9 L10.9 20.8 L13.7 19.5 L11.1 13.8 L16.6 13.4 Z"
TINY = "M3 3 L3 14 L6 11.4 L7.900 15.600 L9.900 14.700 L8 10.600 L12 10.300 Z"
arrow = solid(ARROW)
def badge(body, c=BASE): return solid(TINY) + circle(17, 17, 5.9, "#fff") + circle(17, 17, 4.9, c) + body
def spokes(i, x, y, r):
    a = i * 30
    p = lambda d: f"{x + r * math.cos(math.radians(d)):.2f} {y + r * math.sin(math.radians(d)):.2f}"
    return ring(x, y, r, "#fff", r * 0.62) + ring(x, y, r, PALE, r * 0.4) + path(f"M{p(a)} A{r} {r} 0 0 1 {p(a + 110)}", "none", BASE, r * 0.4)
cursor("default", 4, 3, arrow, "left_ptr arrow top_left_arrow")
cursor("right_ptr", 20, 3, solid("M20 3 L20 18.5 L15.8 14.9 L13.1 20.8 L10.3 19.5 L12.9 13.8 L7.4 13.4 Z"), "draft_large draft_small")
cursor("pointer", 9.5, 2.5, solid("M8 4.200 a1.500 1.500 0 0 1 3 0 V10 l5.500 1.200 a2.500 2.500 0 0 1 2 2.600 L18 18 a4 4 0 0 1 -4 3.500 h-2.500 a4 4 0 0 1 -3.200 -1.600 L4.400 14.600 a1.500 1.500 0 0 1 2.300 -1.900 L8 14 Z"), "hand hand1 hand2 pointing_hand e29285e634086352946a0e7090d73106")
cursor("text", 12, 12, line("M9 4 C11 4 12 5 12 6 C12 5 13 4 15 4 M12 6 V18 M9 20 C11 20 12 19 12 18 C12 19 13 20 15 20", 1.6), "xterm ibeam")
cursor("vertical-text", 12, 12, line("M4 9 C4 11 5 12 6 12 C5 12 4 13 4 15 M6 12 H18 M20 9 C20 11 19 12 18 12 C19 12 20 13 20 15", 1.6))
cursor("wait", 12, 12, "", "watch", [spokes(i, 12, 12, 7.5) for i in range(12)])
cursor("progress", 4, 3, "", "left_ptr_watch half-busy 00000000000000020006000e7e9ffc3f 08e8e1c95fe2fc01f976f1e063a24ccd", [solid(TINY) + spokes(i, 17, 17, 4) for i in range(12)])
cursor("help", 3, 3, badge(small("M15.300 15.800 c0 -2.400 3.400 -2.400 3.400 0 c0 1.300 -1.700 1.200 -1.700 2.400") + circle(17, 19.8, 0.9)), "question_arrow whats_this left_ptr_help 5c6cd98b3f3ebcb1f9c7f1c204630408 d9ce0ab605698f320427677b458ad60b")
cursor("context-menu", 3, 3, badge(small("M14.800 15.300 h4.400 M14.800 17 h4.400 M14.800 18.700 h4.400")))
cursor("copy", 3, 3, badge(small("M17 14.400 V19.600 M14.400 17 H19.600"), "#2f8f4e"), "dnd-copy 1081e37283d90000800003c07f3ef6bf 6407b0e94181790501fd1e167b474872 b66166c04f8c3109214a4fbd64a50fc8")
cursor("alias", 3, 3, badge(small("M14.800 19.200 L19 15 M16 14.800 H19.200 V18")), "link dnd-link 3085a0e285430894940527032f8b26df 640fb0e74195791501fd1ed57b41487f a2a266d0498c3104214a47bd64ab0fc8")
cursor("no-drop", 3, 3, badge(small("M15 15 L19 19 M19 15 L15 19"), "#4a5365"), "dnd-no-drop dnd-none 03b6e0fcb3499374a867c041f52298f0")
cursor("not-allowed", 12, 12, ring(12, 12, 8, "#fff", 5) + ring(12, 12, 8, BASE, 3) + line("M6.500 6.500 L17.500 17.500", 2.4), "forbidden crossed_circle circle")
cursor("crosshair", 12, 12, line("M12 3 V9.500 M12 14.500 V21 M3 12 H9.500 M14.500 12 H21", 1.5), "cross tcross cross_reverse diamond_cross")
cursor("cell", 12, 12, solid("M10 4 h4 v6 h6 v4 h-6 v6 h-4 v-6 h-6 v-4 h6 z"), "plus")
FIST = "M7 11 a1.600 1.600 0 0 1 3 -0.800 a1.600 1.600 0 0 1 3 -0.400 a1.600 1.600 0 0 1 3 0.400 a1.600 1.600 0 0 1 3 1 V15.500 a5 5 0 0 1 -5 5 h-2.500 a5 5 0 0 1 -4.200 -2.300 L4.800 14.800 a1.500 1.500 0 0 1 2.200 -1.900 Z"
PALM = "M7.500 7 a1.500 1.500 0 0 1 3 -0.500 V5 a1.500 1.500 0 0 1 3 0 V6 a1.500 1.500 0 0 1 3 0.500 V8.500 a1.500 1.500 0 0 1 3 0 V15 a6 6 0 0 1 -6 6 h-1.500 a6 6 0 0 1 -5 -2.700 L3.700 13.800 a1.500 1.500 0 0 1 2.400 -1.800 L7.500 13.500 Z"
cursor("grab", 12, 12, solid(PALM) + small("M10.500 7 V11 M13.500 7 V11 M16.500 8.500 V11.500"), "openhand hand_open 9141b49c8149039304290b508d208c20 5aca4d189052212118709018842178c0")
cursor("grabbing", 12, 12, solid(FIST) + small("M10 10.500 V12.500 M13 10.200 V12.500 M16 10.500 V12.500"), "closedhand dnd-move dnd-ask fcf21c00b30f7e3f83fe0dfd12e71cff 208530c400c041818281048008011002")
def arrows(angles):  # one or two arrow heads on a line through the middle
    out = []
    for a in angles:
        p = lambda r, d: f"{12 + r * math.cos(math.radians(a + d)):.2f} {12 - r * math.sin(math.radians(a + d)):.2f}"
        out.append(f"M12 12 L{p(9, 0)} M{p(7.2, 32)} L{p(9.4, 0)} L{p(7.2, -32)}")
    return line(" ".join(out), 2)
for name, angles, also in [
    ("e-resize", [0], "right_side"), ("w-resize", [180], "left_side"), ("n-resize", [90], "top_side"), ("s-resize", [270], "bottom_side"),
    ("ne-resize", [45], "top_right_corner ur_angle"), ("nw-resize", [135], "top_left_corner ul_angle"), ("sw-resize", [225], "bottom_left_corner ll_angle"), ("se-resize", [315], "bottom_right_corner lr_angle"),
    ("ew-resize", [0, 180], "sb_h_double_arrow h_double_arrow size_hor size-hor 028006030e0e7ebffc7f7070c0600140"), ("ns-resize", [90, 270], "sb_v_double_arrow v_double_arrow size_ver size-ver double_arrow 00008160000006810000408080010102"),
    ("nesw-resize", [45, 225], "fd_double_arrow size_bdiag size-bdiag fcf1c3c7cd4491d801f1e1c78f100000"), ("nwse-resize", [135, 315], "bd_double_arrow size_fdiag size-fdiag c7088f0f3e6c8088236ef8e1e3e70000"),
    ("all-scroll", [0, 90, 180, 270], "move fleur size_all size-all 4498f0e0c1937ffe01fd06f973665830 9081237383d90e509aa00f00170e968f"),
]: cursor(name, 12, 12, arrows(angles), also)
cursor("col-resize", 12, 12, arrows([0, 180]) + line("M12 5 V19", 1.8), "split_h 14fef782d02440884392942c11205230")
cursor("row-resize", 12, 12, arrows([90, 270]) + line("M5 12 H19", 1.8), "split_v 2870a09082c103050810ffdffffe0204")
LENS = ring(10, 10, 6, "#fff", 4) + line("M14.800 14.800 L20 20", 2.6) + circle(10, 10, 6, "#fff", 'fill-opacity="0.7"') + ring(10, 10, 6, BASE, 2.2)
cursor("zoom-in", 10, 10, LENS + path("M10 7.500 V12.500 M7.500 10 H12.500", "none", DARK, 1.6), "zoom_in")
cursor("zoom-out", 10, 10, LENS + path("M7.500 10 H12.500", "none", DARK, 1.6), "zoom_out")
cursor("pencil", 4, 20, solid("M4 20 L5.500 15 L16 4.500 a2.500 2.500 0 0 1 3.500 3.500 L9 18.500 Z"))
cursor("X_cursor", 12, 12, line("M6 6 L18 18 M18 6 L6 18", 2.6), "pirate kill")
(cursors / "list").write_text("\n".join(listing) + "\n")
print(f"{sum(1 for f in icons.rglob('*.svg') if not f.is_symlink())} icons, {sum(1 for _ in icons.rglob('*.svg'))} names, {len(listing)} cursors")

# ---- The boot screen: a drop of blood with an arc going round it, and the parts of the password question ----
DROP = "M80 42 c10 17 20 28 20 42 a20 20 0 0 1 -40 0 c0 -14 10 -25 20 -42 z"
def picture(name, w, h, body, defs=""):
    (boot / f"{name}.svg").write_text(f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">' + (f"<defs>{defs}</defs>" if defs else "") + body + "</svg>\n")
FRAMES = 30
for f in range(FRAMES):
    a, b = (math.radians(360 * f / FRAMES + x) for x in (0, 80))
    at = lambda t: f"{80 + 62 * math.cos(t):.2f} {80 + 62 * math.sin(t):.2f}"
    picture(f"throbber-{f + 1:04}", 160, 160, circle(80, 80, 62, "none", f'stroke="{PALE}" stroke-opacity="0.12" stroke-width="5"') + path(f"M{at(a)} A62 62 0 0 1 {at(b)}", "none", LIGHT, 5)
            + path(DROP, "url(#g)") + path("M70 84 a11 11 0 0 0 8 11", "none", PALE, 3, 'stroke-opacity="0.7"'), grad(LIGHT, BASE))
picture("entry", 320, 40, rect(1, 1, 318, 38, 10, "#2a1216", f'stroke="{LIGHT}" stroke-width="2"'))
picture("bullet", 12, 12, circle(6, 6, 4.5, PALE))
picture("lock", 40, 40, path("M13 19 v-5 a7 7 0 0 1 14 0 v5", "none", PALE, 3) + rect(9, 18, 22, 16, 4, PALE) + circle(20, 26, 2.5, DARK))
picture("capslock", 28, 28, path("M14 5 L23 15 h-5 v5 h-8 v-5 h-5 z", "none", PALE, 2) + path("M10 24 h8", "none", PALE, 2))
