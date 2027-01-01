#!/usr/bin/python3
"""Plays the system services that the settings and the panel talk to: NetworkManager, BlueZ, timedated and the
CUPS helper. Usage: system.py DIR; writes DIR/address when ready and DIR/calls while it runs. The printers are in
DIR/printers, which the lpstat of tests/apps.sh prints. DIR/without lists services to leave out.
Avahi finds what is in DIR/near, a list in JSON of [name, type, host, address, port, [text, ...]], as it changes.
It is off while DIR/avahi-off exists."""
import json, os, re, subprocess, sys, dbus, dbus.lowlevel, dbus.mainloop.glib
from gi.repository import GLib

DIR = sys.argv[1]
os.makedirs(DIR, exist_ok=True)
daemon = subprocess.Popen(["dbus-daemon", "--session", "--nofork", "--print-address"], stdout=subprocess.PIPE, text=True)
address = daemon.stdout.readline().strip()
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.bus.BusConnection(address)
without = open(f"{DIR}/without").read().split() if os.path.exists(f"{DIR}/without") else []

NM, NMP = "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager"
P, S, U, B, Y = dbus.ObjectPath, dbus.String, dbus.UInt32, dbus.Boolean, dbus.Byte
vd = lambda **kw: dbus.Dictionary(kw, signature="sv")
raw = lambda t: dbus.ByteArray(t.encode())
paths = lambda *x: dbus.Array([P(p) for p in x], signature="o")

def point(name, strength, flags): return {NM + ".AccessPoint": vd(Ssid=raw(name), Strength=Y(strength), Flags=U(1 if flags else 0), WpaFlags=U(0), RsnFlags=U(flags))}
nm = {
    NMP: {NM: vd(WirelessEnabled=B(True), WirelessHardwareEnabled=B(True), Connectivity=U(4), PrimaryConnectionType=S("802-3-ethernet"))},
    NMP + "/Devices/1": {NM + ".Device": vd(DeviceType=U(1), Interface=S("enp1s0"), State=U(100), ActiveConnection=P(NMP + "/ActiveConnection/1"), Ip4Config=P(NMP + "/IP4Config/1")), NM + ".Device.Wired": vd(Carrier=B(True))},
    NMP + "/Devices/2": {NM + ".Device": vd(DeviceType=U(2), Interface=S("wlan0"), State=U(30), ActiveConnection=P("/"), Ip4Config=P("/")),
        NM + ".Device.Wireless": vd(ActiveAccessPoint=P("/"), AccessPoints=paths(*[f"{NMP}/AccessPoint/{i}" for i in range(1, 6)]))},
    NMP + "/AccessPoint/1": point("Garden", 82, 0x100), NMP + "/AccessPoint/2": point("Garden", 40, 0x100), NMP + "/AccessPoint/3": point("مقهى السلام", 60, 0),
    NMP + "/AccessPoint/4": point("Office", 55, 0x200), NMP + "/AccessPoint/5": point("駅前カフェ", 20, 0x400),
    NMP + "/ActiveConnection/1": {NM + ".Connection.Active": vd(Connection=P(NMP + "/Settings/1"), State=U(2))},
    NMP + "/IP4Config/1": {NM + ".IP4Config": vd(AddressData=dbus.Array([vd(address=S("192.168.1.20"), prefix=U(24))], signature="a{sv}"))},
}
saved = {
    NMP + "/Settings/1": {"connection": vd(id=S("Cable"), type=S("802-3-ethernet")), "ipv4": vd(method=S("auto"))},
    NMP + "/Settings/2": {"connection": vd(id=S("Work"), type=S("vpn")), "vpn": vd()},
}
blue = {
    "/org/bluez/hci0": {"org.bluez.Adapter1": vd(Powered=B(True), Discovering=B(False))},
    "/org/bluez/hci0/dev_1": {"org.bluez.Device1": vd(Adapter=P("/org/bluez/hci0"), Name=S("Headphones"), Alias=S("Headphones"), Icon=S("audio-headset"), Paired=B(True), Connected=B(False)), "org.bluez.Battery1": vd(Percentage=Y(70))},
    "/org/bluez/hci0/dev_2": {"org.bluez.Device1": vd(Adapter=P("/org/bluez/hci0"), Name=S("Keyboard K3"), Alias=S("Keyboard K3"), Icon=S("input-keyboard"), Paired=B(False), Connected=B(False))},
}
if "adapter" in without: blue.clear()
time = {"/org/freedesktop/timedate1": {"org.freedesktop.timedate1": vd(Timezone=S("Europe/Berlin"), NTP=B(True), CanNTP=B(True))}}
owners = {NM: nm, "org.bluez": blue, "org.freedesktop.timedate1": time, "org.opensuse.CupsPkHelper.Mechanism": {}, "org.freedesktop.Avahi": {}}
agent, count = [None], [10]

def plain(x):
    if isinstance(x, dbus.ByteArray): return bytes(x).decode()
    if isinstance(x, dict): return {str(k): plain(v) for k, v in x.items()}
    if isinstance(x, (list, tuple)):
        if x and all(isinstance(e, dbus.Byte) for e in x): return bytes(int(e) for e in x).decode()
        return [plain(e) for e in x]
    if isinstance(x, dbus.Boolean): return bool(x)
    return int(x) if isinstance(x, int) else str(x)
def note(*x):
    with open(f"{DIR}/calls", "a") as f: print(*x, file=f)
def signal(path, iface, member, sig, *args):
    m = dbus.lowlevel.SignalMessage(path, iface, member)
    if sig: m.append(*args, signature=sig)
    bus.send_message(m)
def change(objects, path, iface, **props):
    objects[path][iface].update(props)
    signal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged", "sa{sv}as", iface, vd(**props), [])

def connect(profile, dev, ap, ok=True):
    count[0] += 1
    act = f"{NMP}/ActiveConnection/{count[0]}"
    nm[act] = {NM + ".Connection.Active": vd(Connection=P(profile), State=U(1))}
    if dev != "/":
        change(nm, dev, NM + ".Device", State=U(50), ActiveConnection=P(act))
        if ap != "/": change(nm, dev, NM + ".Device.Wireless", ActiveAccessPoint=P(ap))
    def later():
        if ok:
            change(nm, act, NM + ".Connection.Active", State=U(2))
            if dev != "/": change(nm, dev, NM + ".Device", State=U(100)); signal(dev, NM + ".Device", "StateChanged", "uuu", 100, 50, 0)
        else:
            nm.pop(act)
            change(nm, dev, NM + ".Device", State=U(30), ActiveConnection=P("/")); change(nm, dev, NM + ".Device.Wireless", ActiveAccessPoint=P("/"))
            signal(dev, NM + ".Device", "StateChanged", "uuu", 120, 50, 7)
    GLib.timeout_add(300, later)
    return act

def printers(old=None, new=None):
    f = f"{DIR}/printers"; text = open(f).read() if os.path.exists(f) else "no system default destination\n"
    open(f, "w").write(re.sub(old, new, text, flags=re.M | re.S) if old else text + new)

def network(path, member, a):
    if member == "GetManagedObjects": return "a{oa{sa{sv}}}", nm
    if member == "ListConnections": return "ao", paths(*saved)
    if member == "GetSettings": return "a{sa{sv}}", {k: dbus.Dictionary({n: v for n, v in g.items() if n != "psk"}, signature="sv") for k, g in saved[path].items()}
    if member == "GetSecrets": return "a{sa{sv}}", {a[0]: dbus.Dictionary({n: v for n, v in saved[path].get(a[0], {}).items() if n == "psk"}, signature="sv")}
    if member == "Update": saved[path] = a[0]
    if member == "Delete": del saved[path]; signal(NMP + "/Settings", NM + ".Settings", "ConnectionRemoved", "o", path)
    if member == "ActivateConnection": return "o", connect(a[0], a[1], a[2])
    if member == "AddAndActivateConnection":
        count[0] += 1; p = f"{NMP}/Settings/{count[0]}"; saved[p] = a[0]
        lock = a[0].get("802-11-wireless-security")
        return "oo", P(p), P(connect(p, a[1], a[2], lock is None or lock["psk"] == "correct horse"))
    if member == "DeactivateConnection":
        nm.pop(a[0])
        for d in (NMP + "/Devices/1", NMP + "/Devices/2"):
            if nm[d][NM + ".Device"]["ActiveConnection"] == a[0]: change(nm, d, NM + ".Device", State=U(30), ActiveConnection=P("/"))
        signal(NMP, NM, "StateChanged", "u", 20)

def bluetooth(path, member, a, m):
    if member == "GetManagedObjects": return "a{oa{sa{sv}}}", blue
    if member == "RegisterAgent": agent[0] = (m.get_sender(), a[0])
    if member == "RemoveDevice": blue.pop(a[0]); signal("/", "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", "oas", a[0], ["org.bluez.Device1"])
    if member == "StartDiscovery": change(blue, path, "org.bluez.Adapter1", Discovering=B(True))
    if member in ("Connect", "Disconnect"): change(blue, path, "org.bluez.Device1", Connected=B(member == "Connect"))
    if member == "Pair":
        def yes(*_): note("pairing confirmed"); change(blue, path, "org.bluez.Device1", Paired=B(True)); bus.send_message(dbus.lowlevel.MethodReturnMessage(m))
        def no(e): note("pairing refused"); bus.send_message(dbus.lowlevel.ErrorMessage(m, "org.bluez.Error.AuthenticationRejected", "Rejected"))
        bus.call_async(agent[0][0], agent[0][1], "org.bluez.Agent1", "RequestConfirmation", "ou", (P(path), U(4711)), yes, no)
        return False

def clock(path, member, a):
    if member == "SetTimezone": change(time, path, "org.freedesktop.timedate1", Timezone=a[0])
    if member == "SetNTP": change(time, path, "org.freedesktop.timedate1", NTP=a[0])

def cups(path, member, a):
    if member == "DevicesGet": return "sa{ss}", "", dbus.Dictionary({"device-uri:0": "ipp", "device-uri:1": "ipp://hall.local/ipp/print", "device-info:1": "Hall Printer"}, signature="ss")
    if member == "PrinterAdd": printers(None, f"device for {a[0]}: {a[1]}\nprinter {a[0]} is idle.  enabled since today\n\tDescription: {a[3]}\n")
    if member == "PrinterDelete": printers(rf"^device for {a[0]}:.*?Description:[^\n]*\n", "")
    if member == "PrinterSetEnabled": printers(rf"^printer {a[0]} [^\n]*", f"printer {a[0]} " + ("is idle.  enabled since today" if a[1] else "disabled since today -"))
    return "s", ""

AVAHI, browsers, near = "org.freedesktop.Avahi", {}, []
def item(member, path, x):
    # Everything is there twice, as with IPv4 and IPv6.
    for protocol in (0, 1): signal(path, AVAHI + ".ServiceBrowser", member, "iisssu", 2, protocol, x[0], x[1], "local", U(0))
def look_near():
    global near
    off = os.path.exists(f"{DIR}/avahi-off")
    if off == bool(bus.name_has_owner(AVAHI)) and "avahi" not in without:
        browsers.clear()
        if off: bus.release_name(AVAHI)
        else: bus.request_name(AVAHI)
    new = json.load(open(f"{DIR}/near")) if os.path.exists(f"{DIR}/near") else []
    for path, kind in browsers.items():
        for x in new:
            if x[1] == kind and x not in near: item("ItemNew", path, x)
        for x in near:
            if x[1] == kind and x not in new: item("ItemRemove", path, x)
    near = new
    return True
def avahi(path, member, a):
    if member == "GetHostNameFqdn": return "s", "here.local"
    if member == "Free": del browsers[path]
    if member == "ServiceBrowserNew":
        count[0] += 1; p = f"/Client0/ServiceBrowser{count[0]}"; browsers[p] = a[2]
        def later():
            for x in near:
                if x[1] == a[2]: item("ItemNew", p, x)
            signal(p, AVAHI + ".ServiceBrowser", "AllForNow", "")
        GLib.timeout_add(50, later)
        return "o", P(p)
    if member == "ResolveService":
        x = [x for x in near if x[0] == a[2] and x[1] == a[3]][0]
        if a[5] == 0 and ":" in x[3]: raise Exception("no such address")
        return "iissssisqaayu", 2, a[1], x[0], x[1], "local", x[2], 0, x[3], dbus.UInt16(x[4]), dbus.Array([dbus.ByteArray(t.encode()) for t in x[5]], signature="ay"), U(0)

def handle(_, m):
    if not isinstance(m, dbus.lowlevel.MethodCallMessage): return dbus.lowlevel.HANDLER_RESULT_NOT_YET_HANDLED
    path, iface, member, a = m.get_path(), m.get_interface(), m.get_member(), m.get_args_list(byte_arrays=False)
    who = NM if path.startswith(NMP) else "org.bluez" if path.startswith("/org/bluez") else "org.freedesktop.timedate1"
    if path == "/org/freedesktop": who = NM
    if path == "/": who = "org.bluez" if "ObjectManager" in iface else "org.opensuse.CupsPkHelper.Mechanism"
    if iface.startswith(AVAHI): who = AVAHI
    objects = owners[who]
    try:
        if iface == "org.freedesktop.DBus.Properties":
            props = objects[path][a[0]]
            if member == "Set": note(who, "Set", a[1], plain(a[2])); change(objects, path, a[0], **{str(a[1]): a[2]}); out = None
            elif member == "Get": out = ("v", props[a[1]])
            else: out = ("a{sv}", props)
        else:
            if not member.startswith("Get") and member != "ListConnections": note(who, member, plain(a))
            out = network(path, member, a) if who == NM else bluetooth(path, member, a, m) if who == "org.bluez" else avahi(path, member, a) if who == AVAHI else clock(path, member, a) if "timedate" in who else cups(path, member, a)
        if out is False: return dbus.lowlevel.HANDLER_RESULT_HANDLED
        r = dbus.lowlevel.MethodReturnMessage(m)
        if out: r.append(*out[1:], signature=out[0])
    except Exception as e:
        note("ERROR", path, iface, member, repr(e)); r = dbus.lowlevel.ErrorMessage(m, "org.bloody.Test", repr(e))
    bus.send_message(r)
    return dbus.lowlevel.HANDLER_RESULT_HANDLED

bus._register_object_path("/", handle, None, True)
for name in owners:
    if name.split(".")[-1].lower() not in without: bus.request_name(name)
GLib.timeout_add(200, look_near)
open(f"{DIR}/address", "w").write(address)
try: GLib.MainLoop().run()
finally: daemon.terminate()
