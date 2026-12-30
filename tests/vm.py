#!/usr/bin/env python3
"""Installs the packages in a virtual machine and signs in through the real login screen.

vm.py prepare IMAGE PACKAGES DIR   makes DIR/ready.qcow2 from a cloud image: a user "ana" with the
                                   password "secret", the packages, and our login screen switched on
vm.py test DIR                     starts it, signs in with the keyboard and checks the desktop
vm.py shell DIR [COMMAND]          starts it for looking around; prints how to connect
Needs qemu, KVM and cloud-localds. DIR also gets the screenshots; /tmp is often too small. The machine and its key are for tests only."""
import json, os, pathlib, shlex, socket, subprocess, sys, time

KEYS = {" ": "spc", "\n": "ret", "-": "minus", ".": "dot", "/": "slash"}

class Machine:
    def __init__(self, dir, disk, seed=None):
        self.dir, self.port = pathlib.Path(dir), 22022 + os.getpid() % 1000
        self.qmp_path = self.dir / "qmp.sock"
        self.qmp_path.unlink(missing_ok=True)
        args = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", "2048", "-display", "none", "-vga", "none", "-device", "virtio-vga,xres=1280,yres=800",
                "-device", "virtio-keyboard-pci", "-device", "virtio-tablet-pci", "-device", "virtio-rng-pci", "-audiodev", "none,id=a", "-device", "intel-hda", "-device", "hda-duplex,audiodev=a",
                "-drive", f"file={disk},if=virtio,discard=unmap", "-nic", f"user,model=virtio-net-pci,hostfwd=tcp:127.0.0.1:{self.port}-:22",
                "-qmp", f"unix:{self.qmp_path},server,nowait", "-qmp", f"unix:{self.dir}/second.sock,server,nowait", "-serial", f"file:{self.dir}/serial.txt"]
        if seed: args += ["-drive", f"file={seed},if=virtio,format=raw,readonly=on"]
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

    def ssh(self, command, user="ana", check=True, timeout=600):
        r = subprocess.run(["ssh", "-i", self.dir / "key", "-p", str(self.port), "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=5", f"{user}@127.0.0.1", command],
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
        for c in text: self.press(*(["shift", c.lower()] if c.isupper() else [KEYS.get(c, c)]))

    def click(self, x, y, button="left"):
        # Tablet coordinates run from 0 to 32767 over the 1280x800 screen.
        self.ask("input-send-event", events=[{"type": "abs", "data": {"axis": "x", "value": x * 32767 // 1280}}, {"type": "abs", "data": {"axis": "y", "value": y * 32767 // 800}}])
        for down in (True, False):
            time.sleep(0.05)
            self.ask("input-send-event", events=[{"type": "btn", "data": {"button": button, "down": down}}])

    def shot(self, name):
        self.ask("screendump", filename=str((self.dir / f"{name}.png").resolve()), format="png")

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
            m.ssh("sudo apt-get update -qq && sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends /tmp/p/*.deb foot python3-gi gir1.2-atspi-2.0 at-spi2-core pipewire-audio pkexec", timeout=1500)
            m.ssh("sudo apt-get clean")
        else:
            m.ssh("sudo pacman -Syu --noconfirm --needed foot python-gobject at-spi2-core && sudo pacman -U --noconfirm /tmp/p/*.pkg.tar.zst && sudo pacman -Scc --noconfirm", timeout=1500)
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

def test(dir):
    m = Machine(dir, overlay(dir))
    try:
        m.wait_ssh()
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
        m.type("foot\n")
        m.until("the terminal", "pgrep -x foot", 10)
        time.sleep(1)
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

if __name__ == "__main__":
    what, args = sys.argv[1], sys.argv[2:]
    if what == "prepare": prepare(*args)
    elif what == "test": test(*args)
    elif what == "shell":
        m = Machine(args[0], overlay(args[0]))
        print(f"ssh -i {args[0]}/key -p {m.port} ana@127.0.0.1   (QMP: {args[0]}/second.sock)", flush=True)
        m.process.wait()
