#!/usr/bin/python3
"""A small GTK program for tests/vm.py: opens a file dialog and notes what GTK learns from the desktop."""
import sys, gi
gi.require_version("Gtk", "4.0")
from gi.repository import Gtk, GLib

def say(*words):
    with open(sys.argv[1], "a") as f: print(*words, file=f)
def chosen(dialog, result):
    try: say("file", dialog.open_finish(result).get_path())
    except GLib.Error as e: say("error", e.message)
def start(app):
    window = Gtk.ApplicationWindow(application=app, title="GTK program", default_width=400, default_height=200)
    window.set_child(Gtk.Label(label="A program that is not ours")); window.present()
    s = Gtk.Settings.get_default()
    tell = lambda *_: say("dark", s.get_property("gtk-application-prefer-dark-theme"), s.get_property("gtk-interface-color-scheme").value_nick if s.find_property("gtk-interface-color-scheme") else "")
    s.connect("notify", tell); tell()
    dialog = Gtk.FileDialog(title="Pick something"); GLib.timeout_add(500, lambda: dialog.open(window, None, chosen))
app = Gtk.Application(application_id="org.example.Gtk"); app.connect("activate", start); app.run()
