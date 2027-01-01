#!/usr/bin/env python3
"""Reads an installed theme the way other programs do, with GTK and libXcursor: theme.py NAME"""
import ctypes, os, sys
import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk

name = sys.argv[1]
icons = Gtk.IconTheme.new()
icons.set_custom_theme(name)
for icon in ("folder", "text-x-generic", "user-trash", "audio-volume-high-symbolic", "bloody-files", "application-pdf"):
    found = icons.lookup_icon(icon, 48, 0)
    assert found and "/Bloody" in found.get_filename(), f"{icon}: {found and found.get_filename()}"
    assert found.load_icon().get_width() == 48, icon
assert f"/{name}/" in icons.lookup_icon("folder", 48, 0).get_filename(), "the folder is from another theme"

class Image(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ("version", "size", "width", "height", "xhot", "yhot", "delay")] + [("pixels", ctypes.POINTER(ctypes.c_uint32))]
class Images(ctypes.Structure):
    _fields_ = [("count", ctypes.c_int), ("images", ctypes.POINTER(ctypes.POINTER(Image))), ("name", ctypes.c_char_p)]
os.environ["XCURSOR_PATH"] = ":".join(f"{d}/icons" for d in [os.path.expanduser("~/.local/share")] + os.environ["XDG_DATA_DIRS"].split(":"))
x = ctypes.CDLL("libXcursor.so.1")
x.XcursorLibraryLoadImages.restype = ctypes.POINTER(Images)
for cursor, count in (("default", 1), ("left_ptr", 1), ("pointer", 1), ("text", 1), ("wait", 12), ("progress", 12), ("ew-resize", 1)):
    for size in (24, 48):
        got = x.XcursorLibraryLoadImages(cursor.encode(), name.encode(), size)
        assert got and got.contents.count == count, f"{cursor} {size}"
        i = got.contents.images[0].contents
        assert i.width == size and i.xhot < size and i.yhot < size, f"{cursor} {size}: {i.width}"
accent = 0xb3121d if name == "Bloody" else int(name.split("-")[1], 16)
i = x.XcursorLibraryLoadImages(b"default", name.encode(), 64).contents.images[0].contents
seen = [i.pixels[n] for n in range(i.width * i.height)]
assert seen.count(0xff000000 | accent) > 100, "the pointer is not in the accent"
print("ok: theme", name)
