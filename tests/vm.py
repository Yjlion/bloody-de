#!/usr/bin/env python3
"""Installs the packages in a virtual machine and signs in through the real login screen.

vm.py prepare IMAGE PACKAGES DIR   makes DIR/ready.qcow2 from a cloud image: a user "ana" with the
                                   password "secret", the packages, and our login screen switched on
vm.py test DIR [PART...]           starts it, signs in with the keyboard and checks the desktop; the parts are
                                   desktop, passwords, programs, drives, servers, settings, packages, flatpak (all without one)
                                   BLOODY_NEW="FILE..." puts newly built programs in first
vm.py boot DIR [FOLDER]            boots twice with our boot screen and an encrypted disk, and goes back with --undo;
                                   FOLDER is a tree of files to put in first, such as out/debian/stage
vm.py shell DIR [COMMAND]          starts it for looking around; prints how to connect
Needs qemu, KVM and cloud-localds. DIR also gets the screenshots; /tmp is often too small. The machine and its key are for tests only."""
import json, os, pathlib, shlex, socket, subprocess, sys, time

KEYS = {" ": "spc", "\n": "ret", "-": "minus", ".": "dot", "/": "slash"}
SHIFTED = {":": "semicolon", "|": "backslash", "@": "2", "_": "minus"}

class Machine:
    def __init__(self, dir, disk, seed=None, disks=()):
        self.dir, self.port = pathlib.Path(dir), 22022 + os.getpid() % 1000
        self.qmp_path, self.sticks = self.dir / "qmp.sock", []
        self.qmp_path.unlink(missing_ok=True)
        args = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", "2048", "-display", "none", "-vga", "none", "-device", "virtio-vga,xres=1280,yres=800",
                "-device", "qemu-xhci,id=usb", "-device", "virtio-keyboard-pci", "-device", "virtio-tablet-pci", "-device", "virtio-rng-pci", "-audiodev", "none,id=a", "-device", "intel-hda", "-device", "hda-duplex,audiodev=a",
                "-drive", f"file={disk},if=virtio,discard=unmap", "-nic", f"user,model=virtio-net-pci,hostfwd=tcp:127.0.0.1:{self.port}-:22",
                "-qmp", f"unix:{self.qmp_path},server,nowait", "-qmp", f"unix:{self.dir}/second.sock,server,nowait", "-serial", f"file:{self.dir}/serial.txt"]
        if seed: args += ["-drive", f"file={seed},if=virtio,format=raw,readonly=on"]
        for d in disks: args += ["-drive", f"file={self.dir / d},if=virtio,format=raw"]
        self.process = subprocess.Popen(args)
        for _ in range(100):
            if self.qmp_path.exists(): break
            time.sleep(0.1)
        self.qmp = socket.socket(socket.AF_UNIX)
        self.qmp.connect(str(self.qmp_path))
        self.lines = self.qmp.makefile("r")
        self.lines.readline()
        self.ask("qmp_capabilities")

    def ask(self, command, **args):
        self.qmp.sendall(json.dumps({"execute": command, "arguments": args}).encode() + b"\n")
        while True:
            r = json.loads(self.lines.readline())
            if "error" in r: raise RuntimeError(f"{command}: {r['error']['desc']}")
            if "return" in r: return r["return"]

    def ssh_args(self): return ["ssh", "-i", self.dir / "key", "-p", str(self.port), "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=5"]

    def ssh(self, command, user="ana", check=True, timeout=600):
        r = subprocess.run(self.ssh_args() + [f"{user}@127.0.0.1", command],
                           capture_output=True, text=True, timeout=timeout)
        if check and r.returncode: raise RuntimeError(f"{command}\n{r.stdout[-3000:]}{r.stderr[-3000:]}")
        return r.stdout.strip()

    def wait_ssh(self, seconds=120):
        end = time.time() + seconds
        while time.time() < end:
            try: return self.ssh("true", timeout=10)
            except (RuntimeError, subprocess.TimeoutExpired): time.sleep(1)
        raise RuntimeError("the machine does not answer")

    def until(self, what, command, seconds=30):
        """Waits until a command in the machine succeeds."""
        end = time.time() + seconds
        while time.time() < end:
            if self.ssh(f"({command}) >/dev/null 2>&1 && echo yes", check=False) == "yes": return True
            time.sleep(0.5)
        raise RuntimeError(f"waited in vain: {what}")

    def press(self, *keys):
        """Presses keys together, by QEMU's names."""
        self.ask("send-key", keys=[{"type": "qcode", "data": k} for k in keys], **{"hold-time": 40})
        time.sleep(0.12)

    def type(self, text):
        for c in text: self.press(*(["shift", SHIFTED.get(c, c.lower())] if c.isupper() or c in SHIFTED else [KEYS.get(c, c)]))

    def click(self, x, y, button="left"):
        # Tablet coordinates run from 0 to 32767 over the 1280x800 screen.
        self.ask("input-send-event", events=[{"type": "abs", "data": {"axis": "x", "value": x * 32767 // 1280}}, {"type": "abs", "data": {"axis": "y", "value": y * 32767 // 800}}])
        for down in (True, False):
            time.sleep(0.05)
            self.ask("input-send-event", events=[{"type": "btn", "data": {"button": button, "down": down}}])

    def plug(self, name, megabytes=64):
        """Puts a USB stick in, which keeps what is on it until the machine is gone."""
        file = self.dir / f"{name}.stick"
        if name not in self.sticks:
            file.unlink(missing_ok=True)
            with open(file, "wb") as f: f.truncate(megabytes << 20)
            self.sticks.append(name)
        self.ask("blockdev-add", **{"driver": "raw", "node-name": name, "file": {"driver": "file", "filename": str(file.resolve())}})
        self.ask("device_add", driver="usb-storage", id=f"dev-{name}", drive=name, bus="usb.0", serial=name, removable=True)
        self.until(f"the stick {name}", f"ls /dev/disk/by-id/usb-*{name}*", 15)
        return self.ssh(f"readlink -f /dev/disk/by-id/usb-*{name}*:0")

    def unplug(self, name):
        self.ask("device_del", id=f"dev-{name}")
        self.until(f"the stick {name} to be gone", f"! ls /dev/disk/by-id/usb-*{name}*", 15)
        time.sleep(0.5)
        self.ask("blockdev-del", **{"node-name": name})

    def shot(self, name):
        self.ask("screendump", filename=str((self.dir / f"{name}.png").resolve()), format="png")

    def sees(self, color, least=100):
        """Whether the screen shows this colour in some places."""
        file = self.dir / "look.ppm"
        self.ask("screendump", filename=str(file.resolve()), format="ppm")
        pixels = file.read_bytes()[-1280 * 800 * 3:]
        want, n, at = color.to_bytes(3, "big"), 0, pixels.find(color.to_bytes(3, "big"))
        while at >= 0 and n < least:
            n += at % 3 == 0
            at = pixels.find(want, at + 1)
        return n >= least

    def stop(self):
        try: self.ask("system_powerdown")
        except (RuntimeError, OSError): pass
        try: self.process.wait(60)
        except subprocess.TimeoutExpired: self.process.kill()

def prepare(image, packages, dir):
    dir = pathlib.Path(dir)
    dir.mkdir(parents=True, exist_ok=True)
    if not (dir / "key").exists(): subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "test", "-f", dir / "key"], check=True)
    (dir / "user-data").write_text("#cloud-config\n" + json.dumps({
        "ssh_pwauth": False, "chpasswd": {"expire": False},
        "users": [{"name": "ana", "gecos": "Ana Test", "groups": "sudo" if "deb" in pathlib.Path(image).name else "wheel", "shell": "/bin/bash", "sudo": "ALL=(ALL) NOPASSWD:ALL", "lock_passwd": False, "plain_text_passwd": "secret", "ssh_authorized_keys": [(dir / "key.pub").read_text().strip()]}]}))
    (dir / "meta-data").write_text("instance-id: test\nlocal-hostname: bloody\n")
    subprocess.run(["cloud-localds", dir / "seed.img", dir / "user-data", dir / "meta-data"], check=True)
    if os.statvfs(dir).f_bavail * os.statvfs(dir).f_frsize < 3 << 30: sys.exit(f"{dir} needs 3 GB of free space")
    disk = dir / "ready.qcow2"
    disk.unlink(missing_ok=True)
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-F", "qcow2", "-b", pathlib.Path(image).resolve(), disk, "12G"], check=True)
    m = Machine(dir, disk, dir / "seed.img")
    try:
        m.wait_ssh()
        m.ssh("cloud-init status --wait", check=False)
        archive = subprocess.run(["tar", "cf", "-", "-C", packages, "."], check=True, capture_output=True).stdout
        subprocess.run(["ssh", "-i", dir / "key", "-p", str(m.port), "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR", "ana@127.0.0.1", "mkdir -p /tmp/p && tar xf - -C /tmp/p"], input=archive, check=True)
        if m.ssh("command -v apt-get || true"):
            m.ssh("sudo apt-get update -qq && sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends /tmp/p/*.deb foot python3-gi python3-dbus gir1.2-atspi-2.0 gir1.2-gtk-4.0 gnome-keyring libpam-gnome-keyring libsecret-tools at-spi2-core pipewire-audio pkexec cups cups-client cups-pk-helper gvfs gvfs-fuse gvfs-backends firewalld cryptsetup-bin dosfstools", timeout=1500)
            m.ssh("sudo apt-get clean")
        else:
            m.ssh("sudo pacman -Syu --noconfirm --needed foot python-gobject python-dbus gtk4 gnome-keyring libsecret at-spi2-core cups cups-pk-helper gvfs gvfs-smb firewalld cryptsetup dosfstools && sudo pacman -U --noconfirm /tmp/p/*.pkg.tar.zst && sudo pacman -Scc --noconfirm", timeout=1500)
        # A print queue that writes to a file, and things that should and should not start by themselves.
        m.ssh("echo 'FileDevice Yes' | sudo tee -a /etc/cups/cups-files.conf && sudo systemctl enable cups && sudo systemctl restart cups && sudo lpadmin -p Test -D 'Test printer' -E -v file:///var/spool/cups/tmp/printed -m raw && sudo lpadmin -d Test", timeout=60)
        entry = lambda name, more: m.ssh(f"mkdir -p ~/.config/autostart && printf '[Desktop Entry]\\nType=Application\\nName={name}\\nExec=sh -c \"echo {name} >> /tmp/started\"\\n{more}' > ~/.config/autostart/{name}.desktop")
        entry("once", ""); entry("hidden", "Hidden=true\\n"); entry("other", "OnlyShowIn=GNOME;\\n")
        print(m.ssh("sudo bloody-greeter-setup && sudo touch /etc/cloud/cloud-init.disabled && rm -r /tmp/p && sudo fstrim /"))
    finally:
        m.stop()
    print("ready:", disk)

def overlay(dir):
    disk = pathlib.Path(dir) / "run.qcow2"
    disk.unlink(missing_ok=True)
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-F", "qcow2", "-b", "ready.qcow2", disk], check=True)
    return disk

IN_SESSION = "export XDG_RUNTIME_DIR=/run/user/$(id -u) DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$(id -u)/bus WAYLAND_DISPLAY=wayland-0; "

def others(m):
    """Sound, other programs' dialogs and colours, printing, network: with the real services."""
    here = pathlib.Path(__file__).parent
    for f in ("a11y.py", "portal.py", "gtkapp.py"): subprocess.run(m.ssh_args() + ["ana@127.0.0.1", f"cat > /tmp/{f}"], input=(here / f).read_bytes(), check=True)
    see = lambda app, *words: m.ssh(IN_SESSION + f"python3 /tmp/a11y.py {app} {' '.join(shlex.quote(w) for w in words)}", timeout=40)
    run = lambda command: m.ssh(IN_SESSION + f"systemd-run --user --quiet --setenv=GDK_DEBUG=portals --setenv=GSK_RENDERER=cairo {command}")
    volume = lambda: float(m.ssh(IN_SESSION + "wpctl get-volume @DEFAULT_AUDIO_SINK@").split()[1])
    before = volume(); m.press("volumedown"); m.press("volumedown"); time.sleep(1)
    if not volume() < before: raise RuntimeError(f"the volume stayed at {before}")
    print("volume keys ok:", before, "->", volume())
    m.ssh("mkdir -p ~/Documents && echo 'a page of text' > ~/Documents/page.txt && rm -f /tmp/gtk")
    run("python3 /tmp/gtkapp.py /tmp/gtk")
    m.until("our file dialog for a GTK program", "pgrep -x bloody-portal", 20)
    time.sleep(3); m.shot("a-gtk-dialog")
    m.type("page\n")
    m.until("the GTK program's answer", "grep -q 'file /home/ana/Documents/page.txt' /tmp/gtk", 10)
    print("file dialog in a GTK program ok")
    look = lambda: m.ssh(IN_SESSION + "python3 /tmp/portal.py look | grep -o \"'color-scheme': .\"")
    a = look(); m.ssh("mkdir -p ~/.config/bloody-de; touch ~/.config/bloody-de/settings.toml; sed -i '/^mode/d; /^.appearance.$/d' ~/.config/bloody-de/settings.toml; printf '[appearance]\\nmode = \"light\"\\n' >> ~/.config/bloody-de/settings.toml"); time.sleep(3)
    if look() == a: raise RuntimeError("the portal did not follow the light mode")
    m.shot("b-light")
    themes = m.ssh("grep theme /tmp/gtk | uniq").split("\n")
    if themes != ["theme Adwaita-dark", "theme Adwaita"]: raise RuntimeError(f"the GTK program saw {themes}")
    print("light and dark ok, live in a GTK program too")
    m.ssh("pkill -f gtkapp.py")
    m.ssh(IN_SESSION + "(python3 /tmp/portal.py shot > /tmp/shot 2>&1 &) ; sleep 3"); m.shot("c-screenshot")
    if "answer" not in m.ssh("cat /tmp/shot") and not m.ssh("cat /tmp/shot"): see("bloody-portal", "--press", "Allow")
    m.until("a screenshot through the portal", "grep -q '^0 .*png' /tmp/shot", 15); print("screenshot ok")
    run("bloody-edit /home/ana/Documents/page.txt"); time.sleep(3); m.press("ctrl", "p"); time.sleep(2); m.shot("d-print")
    m.until("the printed page", "lpstat -W completed -o | grep Test- && sudo sh -c 'grep -q \"a page of text\" /var/spool/cups/d*'", 20); print("printing ok")
    m.ssh("pkill -x bloody-edit")
    run("bloody-settings network"); time.sleep(4); m.shot("e-network")
    tree = see("bloody-settings"); print("network page:", "; ".join(l.strip() for l in tree.splitlines() if "ired" in l or "etwork" in l)[:400])
    if "Bluetooth" in tree: raise RuntimeError("Bluetooth is shown without BlueZ")
    see("bloody-settings", "--press", "Printers"); time.sleep(2); m.shot("f-printers")
    if "Test printer" not in see("bloody-settings"): raise RuntimeError("the printer is not in the settings")
    m.ssh("pkill -x bloody-settings"); print("settings ok")

class Window:
    """One of our programs in the machine, used as with a screen reader."""
    def __init__(self, m, command):
        self.m, self.name = m, command.split()[0]
        m.ssh(IN_SESSION + f"systemd-run --user --quiet {command}")

    def tree(self): return self.m.ssh(IN_SESSION + f"python3 /tmp/a11y.py {self.name}", check=False, timeout=60)

    def sees(self, *words, seconds=20):
        """Waits until all the words are shown."""
        end = time.time() + seconds
        while True:
            tree = self.tree()
            missing = [w for w in words if w not in tree]
            if not missing: return tree
            if time.time() > end:
                print(tree)
                raise RuntimeError(f"{self.name} does not show {missing}")
            time.sleep(0.3)

    def press(self, *names):
        self.m.ssh(IN_SESSION + f"python3 /tmp/a11y.py {self.name} --press {' '.join(shlex.quote(n) for n in names)}", timeout=60)

    def focus(self, name): self.m.ssh(IN_SESSION + f"python3 /tmp/a11y.py {self.name} --focus {shlex.quote(name)}", timeout=60)

    def allow(self, what, command, seconds=60):
        """Waits until a command in the machine succeeds, and gives the password whenever it is asked for."""
        end, asked = time.time() + seconds, 0
        while time.time() < end:
            if self.m.ssh(f"({command}) >/dev/null 2>&1 && echo yes", check=False) == "yes": return asked
            if "password text" in self.m.ssh(IN_SESSION + "pgrep -x bloody-polkit >/dev/null && timeout 4 python3 /tmp/a11y.py bloody-polkit", check=False):
                time.sleep(0.5); self.m.shot("permission"); self.m.type("secret\n"); asked += 1; time.sleep(1.5)
        print(self.tree())
        raise RuntimeError(f"waited in vain: {what}")

    def close(self):
        self.m.ssh(f"pkill -x {self.name[:15]}", check=False)
        self.m.until(f"{self.name} to end", f"! pgrep -x {self.name[:15]}", 10)

def drives(m):
    """USB sticks through udisks and GVfs: a plain one and one with a passphrase."""
    disk = m.plug("plain"); m.ssh(f"sudo mkfs.vfat -n STICK {disk}"); m.unplug("plain")
    disk = m.plug("locked"); m.ssh(f"printf geheim | sudo cryptsetup luksFormat -q --pbkdf pbkdf2 --pbkdf-force-iterations 1000 {disk} - && printf geheim | sudo cryptsetup open {disk} t --key-file - && sudo mkfs.ext4 -q -L TRESOR -E root_owner=1000:1000 /dev/mapper/t && sudo cryptsetup close t"); m.unplug("locked")
    m.ssh("mkdir -p ~/Documents && echo 'a page of text' > ~/Documents/page.txt")
    w = Window(m, "bloody-files /home/ana/Documents"); w.sees("page.txt")
    m.type("page"); time.sleep(0.3); m.press("ctrl", "c"); w.sees("1 item copied")
    m.plug("plain"); w.sees("'STICK'"); w.press("STICK")
    m.until("the stick to open", "ls -d /media/ana/STICK /run/media/ana/STICK 2>/dev/null | grep -q .", 20)
    w.sees("0 items"); m.press("ctrl", "v"); w.sees("page.txt, "); m.shot("g-stick")
    m.until("the copy", "cmp ~/Documents/page.txt /media/ana/STICK/page.txt || cmp ~/Documents/page.txt /run/media/ana/STICK/page.txt", 10)
    w.press("Eject STICK"); w.sees("STICK can be unplugged now")
    if m.ssh("mount | grep STICK || true"): raise RuntimeError("the stick is still in use")
    m.unplug("plain"); m.plug("plain"); w.sees("'STICK'"); w.press("STICK"); w.sees("page.txt, "); w.press("Eject STICK"); w.sees("unplugged now"); print("USB stick ok, and the copy was still there after unplugging")
    m.plug("locked"); tree = w.sees("ncrypted")
    name = next(l.split("'")[1] for l in tree.splitlines() if "ncrypted" in l and "button" in l and "Eject" not in l)
    w.press(name); w.sees("password text"); time.sleep(0.5); m.type("falsch\n"); time.sleep(4); m.shot("h-wrong-passphrase")
    if "password text" not in w.tree(): w.press(name); w.sees("password text")
    time.sleep(0.5); m.type("geheim\n"); w.sees("lost+found", seconds=30); m.shot("i-locked-stick")
    w.press("Eject TRESOR"); w.sees("TRESOR can be unplugged now"); m.until("the stick to be locked again", "! ls /dev/mapper/luks-*", 10); m.unplug("locked")
    w.close(); print("stick with a passphrase ok")

def servers(m):
    """A folder of another computer: this one, through its SSH server."""
    m.ssh("echo 'PasswordAuthentication yes' | sudo tee /etc/ssh/sshd_config.d/00-test.conf && (sudo systemctl reload ssh 2>/dev/null || sudo systemctl reload sshd); mkdir -p ~/far && echo eins > ~/far/one.txt; mkdir -p ~/near; echo zwei > ~/near/two.txt")
    w = Window(m, "bloody-files /home/ana/near"); w.sees("two.txt"); m.type("two"); time.sleep(0.3); m.press("ctrl", "c"); w.sees("1 item copied")
    w.press("Connect to a server"); w.sees("entry 'Address'")
    address = m.ssh("ip -o route get 10.0.2.2").split(" src ")[1].split()[0]  # GVfs trusts "localhost" without a question
    m.type(f"sftp://ana@{address}/home/ana/far\n")
    w.sees("Log In Anyway"); m.shot("j-host-key"); w.press("Log In Anyway"); w.sees("password text"); time.sleep(0.5); m.type("secret\n")
    w.sees("one.txt, 5 bytes"); m.press("ctrl", "v"); m.until("the copy on the server", "cmp ~/near/two.txt ~/far/two.txt", 15); w.sees("two.txt, "); m.shot("k-server")
    w.press(f"Eject ana on {address}"); w.sees("is disconnected"); w.close(); print("server ok")

def settings(m):
    """Services, logs and the firewall, with the real services and the real permission prompt."""
    w = Window(m, "bloody-settings services"); w.sees("cups.service, Running"); w.press("cups.service, Running", "Stop")
    if not w.allow("cups to stop", "! systemctl is-active cups.service"): raise RuntimeError("a system service was stopped without a password")
    w.sees("button 'Start'"); m.shot("l-service"); w.press("Start"); w.allow("cups to start", "systemctl is-active cups.service"); w.press("Close"); print("services ok")
    m.ssh("sudo logger -p user.err -t vmtest 'the marked entry'")
    w.press("Logs"); w.sees("entr"); w.press("System log")
    may = m.ssh("cat /var/log/journal/*/system.journal /run/log/journal/*/system.journal 2>/dev/null | head -c1 | wc -c") == "1"
    asked = w.allow("the system's log", IN_SESSION + "python3 /tmp/a11y.py bloody-settings | grep 'systemd-logind: '")
    # Our own visits fill the log, so only its errors.
    w.press("Everything", "Only errors"); w.allow("the filtered log", IN_SESSION + "python3 /tmp/a11y.py bloody-settings | grep 'vmtest: the marked entry'")
    if not asked and not may: raise RuntimeError("the system's log was shown without a password")
    m.shot("m-log"); print("logs ok,", "with" if asked else "without", "a password")
    m.ssh("sudo systemctl start firewalld"); w.press("Firewall"); w.allow("the firewall page", IN_SESSION + "python3 /tmp/a11y.py bloody-settings | grep 'Remove: ssh'")
    w.press("Let in a service"); m.type("kdeconnect\n")
    w.allow("the service in the firewall", "sudo firewall-cmd --list-services | grep -w kdeconnect && sudo firewall-cmd --permanent --list-services | grep -w kdeconnect")
    w.focus("Port"); m.type("5353"); w.press("UDP", "Open")
    w.allow("the port in the firewall", "sudo firewall-cmd --list-ports | grep 5353/udp && sudo firewall-cmd --permanent --list-ports | grep 5353/udp"); w.sees("Remove: 5353 UDP"); m.shot("n-firewall")
    m.ssh("sudo firewall-cmd --reload"); m.ssh("sudo firewall-cmd --list-ports | grep 5353/udp"); m.ssh("sudo systemctl stop firewalld")
    w.close(); print("firewall ok, also after a restart of it")

def packages(m):
    """A small package from the distribution, there and back."""
    # PackageKit asks NetworkManager whether there is a network, which in cloud images something else looks after.
    m.ssh("sudo systemctl start NetworkManager; i=$(ip -o route get 10.0.2.2 | sed 's/.* dev \\([^ ]*\\).*/\\1/'); sudo nmcli device set $i managed yes; sudo nmcli device connect $i", check=False, timeout=60)
    m.until("NetworkManager to be connected", "nmcli -t -f STATE general | grep -x connected", 40)
    w = Window(m, "bloody-packages cowsay"); w.sees("'cowsay'", seconds=90); w.press("cowsay"); w.sees("button 'Install'"); w.press("Install")
    time.sleep(1); m.until("the plan", IN_SESSION + "python3 /tmp/a11y.py bloody-packages | grep \"button 'Cancel'\"", 60); m.shot("o-plan")
    if m.ssh("command -v cowsay || ls /usr/games/cowsay 2>/dev/null || true"): raise RuntimeError("it was installed before the answer")
    w.press("Install"); w.allow("cowsay to be installed", "command -v cowsay || test -x /usr/games/cowsay", 120); w.sees("cowsay, Installed", seconds=60); m.shot("p-installed")
    w.press("cowsay, Installed", "Remove"); m.until("the plan", IN_SESSION + "python3 /tmp/a11y.py bloody-packages | grep \"button 'Cancel'\"", 60)
    w.press("Remove"); w.allow("cowsay to be removed", "! command -v cowsay && ! test -e /usr/games/cowsay", 120); w.sees("Finished", seconds=30); w.close(); print("packages ok")

FLATPAK = r"""set -e; rm -rf ~/fp; mkdir ~/fp; cd ~/fp
mkdir -p rt/files/bin rt/usr/bin app/files/bin app/export/share/applications; cp /bin/sh rt/files/bin/
printf '[Runtime]\nname=org.bloody.Runtime\nruntime=org.bloody.Runtime/x86_64/1\nsdk=org.bloody.Runtime/x86_64/1\n' > rt/metadata; flatpak build-export -r repo rt 1
printf '#!/bin/sh\necho hello\n' > app/files/bin/hello; chmod +x app/files/bin/hello
printf '[Application]\nname=org.bloody.Hello\nruntime=org.bloody.Runtime/x86_64/1\nsdk=org.bloody.Runtime/x86_64/1\ncommand=hello\n[Context]\nfilesystems=home;\n' > app/metadata
printf '[Desktop Entry]\nType=Application\nName=Hello\nExec=hello\n' > app/export/share/applications/org.bloody.Hello.desktop
flatpak build-export repo app stable
mkdir -p app/files/share/app-info/xmls; printf '<?xml version="1.0"?><components version="0.8"><component type="desktop-application"><id>org.bloody.Hello</id><name>Hello</name><summary>Says hello</summary><bundle type="flatpak" runtime="org.bloody.Runtime/x86_64/1">app/org.bloody.Hello/x86_64/stable</bundle></component></components>' > app/files/share/app-info/xmls/org.bloody.Hello.xml; gzip -kf app/files/share/app-info/xmls/org.bloody.Hello.xml
flatpak build-export repo app stable; flatpak build-update-repo repo
"""

def flatpak(m):
    """A tiny program from a source made here, for me and for everybody."""
    m.ssh(FLATPAK)
    m.ssh(IN_SESSION + "flatpak remote-add --user --no-gpg-verify local ~/fp/repo; sudo flatpak remote-add --system --no-gpg-verify local ~/fp/repo; flatpak update --user --appstream; sudo flatpak update --system --appstream", check=False)
    for where, there in (("Only for me", "~/.local/share/flatpak"), ("For everybody", "/var/lib/flatpak")):
        w = Window(m, "bloody-flatpak hello"); w.sees(where)
        if where != "Only for me": w.press(where, "Search"); w.focus("Search"); m.type("hello\n")
        w.sees("'Hello'", seconds=30); w.press("Hello"); w.sees("your files", "button 'Install'"); w.press("Install"); w.sees("org.bloody.Runtime"); m.shot("q-flatpak"); w.press("Install")
        asked = w.allow(f"the program in {there}", f"test -e {there}/exports/share/applications/org.bloody.Hello.desktop"); w.sees("Hello, Installed", seconds=30)
        # The menu knows it at once.
        m.press("meta_l"); time.sleep(1.5); m.type("hello"); time.sleep(1); m.shot("r-menu")
        if "Hello" not in m.ssh(IN_SESSION + "python3 /tmp/a11y.py bloody-panel", check=False): raise RuntimeError(f"the menu does not show the program installed in {there}")
        m.press("esc"); m.press("esc")
        w.press("Hello, Installed", "Remove"); w.sees("button 'Cancel'"); w.press("Remove"); w.allow("the program to go", f"! test -e {there}/exports/share/applications/org.bloody.Hello.desktop"); w.close()
        print("flatpak ok:", where, "with" if asked else "without", "a password")

def passwords(m):
    """Signing in opens the password store: nothing asks, and what is stored is there after the program that stored it."""
    locked = "busctl --user get-property org.freedesktop.secrets /org/freedesktop/secrets/collection/login org.freedesktop.Secret.Collection Locked"
    # The first time the keyring is only made, and programs have to see it.
    m.until("the new keyring", IN_SESSION + locked, 15)
    m.ssh(IN_SESSION + "bloody-session logout"); m.until("the login screen", "pgrep -x bloody-greeter && ! pgrep -x bloody-panel", 20); time.sleep(4)
    m.type("secret\n"); m.until("the panel", IN_SESSION + "gdbus wait --session --timeout 1 org.bloody.Panel"); time.sleep(2)
    m.ssh(IN_SESSION + "printf towel | timeout 10 secret-tool store --label=Test what test", timeout=30)
    r = m.ssh(IN_SESSION + "timeout 10 secret-tool lookup what test; " + locked, timeout=30)
    if "towel" not in r or "b false" not in r or m.ssh("pgrep gcr-prompter || true"): raise RuntimeError(f"the password store was not opened by signing in: {r}")
    w = Window(m, "bloody-passwords"); w.sees("Test"); time.sleep(1); m.shot("t-passwords"); w.close()
    print("passwords ok")

def programs(m):
    """The newer programs as the packages install them, and the browser's sandbox with the system's own rules."""
    m.ssh("mkdir -p ~/Documents && echo '<title>Vmseite</title><h1>In the sandbox</h1>' > ~/Documents/vmseite.html && cd ~/Documents && tar czf pack.tar.gz vmseite.html")
    for command, words in (("bloody-hardware", ["Memory"]), ("bloody-characters", ["Search"]), ("bloody-archive /home/ana/Documents/pack.tar.gz", ["vmseite.html"]), ("bloody-player", ["Open"]), ("bloody-documents", ["Open"]), ("bloody-web /home/ana/Documents/vmseite.html", ["Vmseite"])):
        w = Window(m, command); w.sees(*words, seconds=40); time.sleep(2); m.shot(f"s-{w.name}")
        if w.name == "bloody-web" and not m.ssh("pgrep -x bwrap || true"): raise RuntimeError("the page is not in a sandbox")
        w.close()
    print("new programs ok")

PARTS = {"passwords": passwords, "programs": programs, "drives": drives, "servers": servers, "settings": settings, "packages": packages, "flatpak": flatpak}

def test(dir, *parts):
    m = Machine(dir, overlay(dir))
    try:
        m.wait_ssh()
        for new in os.environ.get("BLOODY_NEW", "").split():
            name = pathlib.Path(new).name
            subprocess.run(m.ssh_args() + ["ana@127.0.0.1", f"sudo sh -c 'cat > /usr/bin/{name}.new && chmod 755 /usr/bin/{name}.new && mv /usr/bin/{name}.new /usr/bin/{name}'"], input=pathlib.Path(new).read_bytes(), check=True)
        m.until("the login screen", "pgrep -x bloody-greeter && sudo journalctl -t bloody-greeter")
        time.sleep(4)
        m.shot("1-login")
        m.type("wrong\n")
        time.sleep(4)
        m.shot("2-wrong")
        if m.ssh("pgrep -x bloody-panel || true"): raise RuntimeError("a wrong password signed in")
        m.type("secret\n")
        m.until("the panel", IN_SESSION + "gdbus wait --session --timeout 1 org.bloody.Panel")
        m.until("the permission prompt", "pgrep -x bloody-polkit")
        time.sleep(3)
        m.shot("3-desktop")
        print(m.ssh("loginctl list-sessions --no-legend; systemctl --user is-active bloody-session.target graphical-session.target pipewire wireplumber", check=False))
        started = m.ssh("cat /tmp/started")
        if started != "once": raise RuntimeError(f"started by themselves: {started}")
        print("autostart ok")
        subprocess.run(m.ssh_args() + ["ana@127.0.0.1", "cat > /tmp/a11y.py"], input=(pathlib.Path(__file__).parent / "a11y.py").read_bytes(), check=True)
        for name, part in PARTS.items():
            if not parts or name in parts: part(m)
        if parts and "desktop" not in parts: return print("ok: vm", *parts)
        others(m)
        # The permission prompt: pkexec asks for this user's password.
        m.ssh(IN_SESSION + "rm -f /tmp/asked; systemd-run --user --quiet sh -c 'pkexec id -u > /tmp/asked 2>&1'")
        time.sleep(3)
        m.shot("4-permission")
        m.type("nope\n")
        time.sleep(4)
        m.shot("5-permission-wrong")
        m.type("secret\n")
        m.until("pkexec to run", "grep -qx 0 /tmp/asked", 15)
        # Super+L locks; the wrong password keeps it locked.
        m.press("meta_l", "l")
        m.until("the lock screen", IN_SESSION + "gdbus wait --session --timeout 1 org.bloody.Lock")
        time.sleep(1)
        m.type("wrong\n")
        time.sleep(3)
        m.shot("6-locked")
        m.ssh("pgrep -x bloody-lock")
        m.type("secret\n")
        m.until("the screen to unlock", "! pgrep -x bloody-lock", 15)
        m.ssh("sudo loginctl lock-sessions")
        m.until("logind's lock request", IN_SESSION + "gdbus wait --session --timeout 1 org.bloody.Lock")
        time.sleep(1)
        m.type("secret\n")
        m.until("the screen to unlock", "! pgrep -x bloody-lock", 15)
        # A press of Super alone opens the menu; searching starts a terminal.
        m.press("meta_l")
        time.sleep(1.5)
        m.type("terminal\n")
        m.until("the terminal", "pgrep -x bloody-terminal", 10)
        time.sleep(2)
        m.type("id -un | tee /tmp/typed\n")
        m.until("a command in the terminal", "grep -qx ana /tmp/typed", 10)
        time.sleep(0.5)
        m.shot("7-terminal")
        m.ssh(IN_SESSION + "bloody-session logout")
        m.until("the login screen again", "pgrep -x bloody-greeter && ! pgrep -x bloody-panel", 20)
        time.sleep(3)
        m.shot("8-login-again")
        print("ok: vm")
    except Exception:
        m.shot("failed")
        print(m.ssh("sudo journalctl -b --no-pager -p info -t bloody-greeter -t bloody-session -t greetd -t polkitd -t pkexec -u greetd | tail -60", check=False))
        raise
    finally:
        m.stop()

def boot(dir, tree=None):
    """Debian only: on Arch the HOOKS and the boot loader are the user's to change."""
    with open(pathlib.Path(dir) / "secret.disk", "wb") as f: f.truncate(64 << 20)
    m = Machine(dir, overlay(dir), disks=["secret.disk"])
    def restart(answer=None, name="boot"):
        before = m.ssh("cat /proc/sys/kernel/random/boot_id")
        m.ssh("sudo systemctl reboot", check=False)
        shown = 0
        for i in range(40):
            time.sleep(1)
            m.shot(f"{name}-{i:02}")
            shown = shown + 1 if m.sees(0xc4464f) else 0
            if shown == 4: break
        else: raise RuntimeError("our boot screen did not show")
        if answer:
            m.type(answer + "\n")
            drop = False
            for i in range(8):
                time.sleep(0.5)
                m.shot(f"{name}-after-{i}")
                # The turning arc is much larger than the bar is so early.
                drop = drop or m.sees(0xc4464f, 300)
            if not drop: raise RuntimeError("the boot screen has no picture")
        m.until("another start", f"[ $(cat /proc/sys/kernel/random/boot_id) != {before} ]", 60)
    try:
        m.wait_ssh()
        if tree: subprocess.run(m.ssh_args() + ["ana@127.0.0.1", "sudo tar xf - --no-same-owner -C /"], input=subprocess.run(["tar", "cf", "-", "-C", tree, "usr/bin/bloody-plymouth-setup", "usr/share/plymouth"], check=True, capture_output=True).stdout, check=True)
        m.ssh("sudo DEBIAN_FRONTEND=noninteractive sh -c 'apt-get update -qq && apt-get install -y -qq plymouth plymouth-themes plymouth-label cryptsetup-initramfs'")
        config = m.ssh("cat /etc/plymouth/plymouthd.conf; sudo plymouth-set-default-theme")
        said = m.ssh("sudo bloody-plymouth-setup 2>&1")
        if "splash" not in said: raise RuntimeError(f"no word about the missing option: {said}")
        m.ssh("sudo bloody-plymouth-setup 2>&1")
        if m.ssh("sudo plymouth-set-default-theme") != "bloody": raise RuntimeError("the theme was not set")
        # A disk that has to be opened before the real system starts.
        m.ssh("d=$(lsblk -dno NAME,SIZE | grep ' 64M' | cut -d' ' -f1); printf secret | sudo cryptsetup luksFormat -q --pbkdf-memory 65536 /dev/$d - && echo \"data UUID=$(sudo blkid -s UUID -o value /dev/$d) none luks,initramfs\" | sudo tee /etc/crypttab")
        m.ssh("printf 'GRUB_TIMEOUT=0\\nGRUB_CMDLINE_LINUX=\\nGRUB_CMDLINE_LINUX_DEFAULT=\"quiet splash\"\\nGRUB_TERMINAL=console\\n' | sudo tee /etc/default/grub.d/zz-test.cfg && sudo update-grub 2>&1 && sudo update-initramfs -u 2>&1")
        restart("secret")
        m.ssh("test -e /dev/mapper/data")
        print(m.ssh("sudo bloody-plymouth-setup --undo 2>&1 | tail -n 1"))
        if m.ssh("cat /etc/plymouth/plymouthd.conf; sudo plymouth-set-default-theme") != config: raise RuntimeError("the old settings did not come back")
        if "Nothing" not in m.ssh("sudo bloody-plymouth-setup --undo"): raise RuntimeError("undone twice")
        print("ok: vm boot")
    except Exception:
        m.shot("failed")
        raise
    finally:
        m.stop()

if __name__ == "__main__":
    what, args = sys.argv[1], sys.argv[2:]
    if what == "prepare": prepare(*args)
    elif what == "test": test(*args)
    elif what == "boot": boot(*args)
    elif what == "shell":
        m = Machine(args[0], overlay(args[0]))
        print(f"ssh -i {args[0]}/key -p {m.port} ana@127.0.0.1   (QMP: {args[0]}/second.sock)", flush=True)
        m.process.wait()
