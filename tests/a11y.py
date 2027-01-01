#!/usr/bin/env python3
"""Walks an app's accessibility tree the way a screen reader does.

a11y.py APP            prints the tree; fails on controls without a name
a11y.py APP --read NAME        prints the text in the field NAME
a11y.py APP --text NAME VALUE  waits until the field NAME holds VALUE
a11y.py APP --where DX DY NAME...  prints the middle of controls
a11y.py APP --focus NAME       moves the keyboard to a field
a11y.py APP --exercise additionally drives tests/smoke's controls window
"""
import sys, time
import gi
gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, Gio, GLib

INTERACTIVE = {Atspi.Role.BUTTON, Atspi.Role.CHECK_BOX, Atspi.Role.RADIO_BUTTON, Atspi.Role.ENTRY, Atspi.Role.PASSWORD_TEXT, Atspi.Role.LIST_ITEM}

def enable():
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    bus.call_sync("org.a11y.Bus", "/org/a11y/bus", "org.freedesktop.DBus.Properties", "Set",
                  GLib.Variant("(ssv)", ("org.a11y.Status", "IsEnabled", GLib.Variant("b", True))), None, 0, 5000)

def find_app(name, wait=8.0):
    end = time.time() + wait
    while time.time() < end:
        desktop = Atspi.get_desktop(0)
        for i in range(desktop.get_child_count()):
            app = desktop.get_child_at_index(i)
            # Newer web engines show their pages as a second program of the same name.
            if app and app.get_name() == name and app.get_child_count() > 0 and app.get_toolkit_name() != "WPEPlatform":
                return app
        pump(0.1)
    sys.exit(f"FAIL: {name} is not on the accessibility bus")

def pump(seconds):
    end = time.time() + seconds
    while time.time() < end:
        while GLib.MainContext.default().iteration(False):
            pass
        time.sleep(0.01)

def walk(node, depth=0):
    yield node, depth
    for i in range(node.get_child_count()):
        child = node.get_child_at_index(i)
        if child:
            assert child.get_parent() == node, f"wrong parent for {child.get_name()!r}"
            assert child.get_index_in_parent() == i, f"wrong index for {child.get_name()!r}"
            yield from walk(child, depth + 1)

def states(node):
    return sorted(s.value_nick for s in node.get_state_set().get_states())

def main():
    enable()
    app = find_app(sys.argv[1])
    pump(0.3)
    if "--read" in sys.argv:
        field = by_name(app, sys.argv[sys.argv.index("--read") + 1]).get_text_iface()
        print(Atspi.Text.get_text(field, 0, -1))
        return
    if "--text" in sys.argv:
        name, want = sys.argv[-2:]
        for _ in range(50):
            got = Atspi.Text.get_text(by_name(app, name).get_text_iface(), 0, -1)
            if got == want:
                return print(f"ok: {name} holds {want!r}")
            pump(0.1)
        sys.exit(f"FAIL: {name} holds {got!r}, want {want!r}")
    if "--where" in sys.argv:
        # The middle of controls in window coordinates, moved by an offset: --where DX DY NAME...
        at = sys.argv.index("--where")
        dx, dy = int(sys.argv[at + 1]), int(sys.argv[at + 2])
        for name in sys.argv[at + 3:]:
            e = by_name(app, name).get_extents(Atspi.CoordType.WINDOW)
            print(f"{dx + e.x + e.width // 2},{dy + e.y + e.height // 2}")
        return
    if "--focus" in sys.argv:
        by_name(app, sys.argv[sys.argv.index("--focus") + 1]).get_component_iface().grab_focus()
        return pump(0.4)
    if "--press" in sys.argv:
        # Does what a screen reader does to press a control.
        for name in sys.argv[sys.argv.index("--press") + 1:]:
            by_name(app, name, True).get_action_iface().do_action(0)
            pump(0.4)
        return
    unnamed = []
    for node, depth in walk(app):
        e = node.get_component_iface() and node.get_extents(Atspi.CoordType.WINDOW)
        box = f" {e.x},{e.y} {e.width}x{e.height}" if e else ""
        print("  " * depth + f"{node.get_role_name()} {plain(node.get_name())!r}{box} [{' '.join(states(node))}]")
        if node.get_role() in INTERACTIVE and not node.get_name():
            unnamed.append(f"{node.get_role_name()} in {node.get_parent().get_name()!r}{box}")
    if unnamed:
        sys.exit(f"FAIL: controls without a name: {unnamed}")
    if "--exercise" in sys.argv:
        exercise(app)
    print("ok: a11y")

def plain(name):
    """Without the invisible marks that keep names in their own direction."""
    return "".join(c for c in name if c not in "\u2066\u2067\u2068\u2069")

def by_name(app, name, button=False):
    # On a slow machine a button to press may take a moment to appear.
    for _ in range(10 if button else 1):
        found = [n for n, _ in walk(app) if plain(n.get_name()) == name and (not button or n.get_action_iface())]
        if found or not button: break
        pump(0.3)
    # A row and the button that fills it have the same name.
    for node in found:
        if not button or node.get_role() != Atspi.Role.LIST_ITEM:
            return node
    if found:
        return found[0]
    sys.exit(f"FAIL: nothing is named {name!r}")

def exercise(app):
    heard = []
    kinds = ["object:state-changed:focused", "object:state-changed:checked", "object:property-change:accessible-name",
             "object:text-changed", "object:text-caret-moved"]
    listener = Atspi.EventListener.new(lambda e: heard.append((e.type, e.detail1, e.source.get_name())))
    for k in kinds:
        listener.register(k)
    save = by_name(app, "Save 0")
    assert save.get_action_iface().get_n_actions() == 1
    save.get_action_iface().do_action(0)
    pump(0.6)
    save.clear_cache()
    assert save.get_name() == "Save 1", f"pressing did not work: {save.get_name()!r}"
    box = by_name(app, "Remember")
    assert box.get_state_set().contains(Atspi.StateType.CHECKED)
    box.get_action_iface().do_action(0)
    pump(0.6)
    assert not box.get_state_set().contains(Atspi.StateType.CHECKED)
    off = by_name(app, "Unavailable")
    assert not off.get_state_set().contains(Atspi.StateType.ENABLED)
    field = by_name(app, "Your name")
    text = field.get_text_iface()
    assert Atspi.Text.get_text(text, 0, -1) == "Ada", Atspi.Text.get_text(text, 0, -1)
    field.get_component_iface().grab_focus()
    pump(0.6)
    assert field.get_state_set().contains(Atspi.StateType.FOCUSED), "focus did not move"
    secret = by_name(app, "Password")
    assert secret.get_role() == Atspi.Role.PASSWORD_TEXT, secret.get_role_name()
    for h in heard:
        print("  event", h)
    assert ("object:state-changed:focused", 1, "Your name") in heard
    assert any(t == "object:state-changed:checked" and d == 0 for t, d, _ in heard)

main()
