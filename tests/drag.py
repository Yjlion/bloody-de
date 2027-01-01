#!/usr/bin/python3
"""A GTK program that takes dropped and pasted files and offers one, for tests/apps.sh. It writes what it gets to a file.
Usage: drag.py LOG FILE-TO-OFFER. Keys: v pastes, c copies the file as an address list, x cuts it as Nautilus does."""
import sys, gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk, Gdk, GLib

log, offered = sys.argv[1], GLib.filename_to_uri(sys.argv[2])
NAUTILUS = Gdk.Atom.intern("x-special/gnome-copied-files", False)
def say(*words):
    with open(log, "a") as f: print(*words, file=f)
def dropped(_w, context, _x, _y, data, _info, time):
    say("dropped", context.get_selected_action().value_nicks, *data.get_uris()); context.finish(True, False, time)
def pasted(board):
    got = board.wait_for_contents(NAUTILUS)
    say("pasted", repr(got.get_data().decode()) if got else None, *(board.wait_for_uris() or []))
def key(window, event):
    board = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
    name = Gdk.keyval_name(event.keyval)
    if name == "v": pasted(board)
    if name in ("c", "x"):
        # PyGObject cannot give a clipboard an owner of its own, so a widget owns it. On Wayland GTK 3 then offers one kind only.
        window.verb = "copy" if name == "c" else "cut"
        Gtk.selection_clear_targets(window, Gdk.SELECTION_CLIPBOARD)
        Gtk.selection_add_target(window, Gdk.SELECTION_CLIPBOARD, Gdk.Atom.intern("text/uri-list", False) if name == "c" else NAUTILUS, 1)
        say("owns", Gtk.selection_owner_set(window, Gdk.SELECTION_CLIPBOARD, event.time))
def wanted(window, data, info, _time):
    if data.get_target() == NAUTILUS: data.set(NAUTILUS, 8, f"{window.verb}\n{offered}".encode())
    else: data.set_uris([offered])

window = Gtk.Window(title="GTK target", default_width=300, default_height=200)
area = Gtk.EventBox(); area.add(Gtk.Label(label="Drop here")); window.add(area)
target = [Gtk.TargetEntry.new("text/uri-list", 0, 0)]
area.drag_dest_set(Gtk.DestDefaults.ALL, target, Gdk.DragAction.COPY | Gdk.DragAction.MOVE); area.connect("drag-data-received", dropped)
area.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, target, Gdk.DragAction.COPY | Gdk.DragAction.MOVE)
area.connect("drag-data-get", lambda _w, _c, data, _i, _t: data.set_uris([offered]))
area.connect("drag-end", lambda _w, context: say("ended", context.get_selected_action().value_nicks))
window.connect("key-press-event", key); window.connect("selection-get", wanted); window.connect("destroy", Gtk.main_quit)
window.show_all(); Gtk.main()
