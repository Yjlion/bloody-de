#!/usr/bin/env python3
"""hardware.py DIR: a laptop made of files, for BLOODY_HARDWARE. `hardware.py DIR run` keeps its counters moving."""
import os, pathlib, sys, time

root = pathlib.Path(sys.argv[1])
def put(path, text):
    p = root / path
    p.parent.mkdir(parents=True, exist_ok=True)
    new = p.with_name(p.name + ".new")
    new.write_bytes(text if isinstance(text, bytes) else (text + "\n").encode())
    os.replace(new, p)
def many(base, **files):
    for k, v in files.items(): put(f"{base}/{k}", v)

def moving(k):
    """Two of four threads busy, some traffic, after k seconds."""
    cpu = lambda busy, all_: f"{int(busy * k)} 0 0 {int((all_ - busy) * k)} 0 0 0 0 0 0"
    put("proc/stat", f"cpu  {cpu(200, 400)}\ncpu0 {cpu(100, 100)}\ncpu1 {cpu(75, 100)}\ncpu2 {cpu(25, 100)}\ncpu3 {cpu(0, 100)}\nintr 1")
    put("proc/net/dev", f"Inter-| Receive\n face |bytes\n    lo: 5 0 0 0 0 0 0 0 5 0 0 0 0 0 0 0\n  wlan0: {int(2500000 * k)} 9 0 0 0 0 0 0 {int(400000 * k)} 9 0 0 0 0 0 0")
    put("proc/diskstats", f" 259 0 nvme0n1 1 0 {int(24000 * k)} 1 1 0 {int(4000 * k)} 1 0 1 1\n 259 1 nvme0n1p1 1 0 {int(24000 * k)} 1 1 0 {int(4000 * k)} 1 0 1 1")
if sys.argv[2:]:
    start = time.monotonic()
    while root.exists(): moving(1 + time.monotonic() - start); time.sleep(0.05)
    sys.exit()
moving(1)

threads = "\n\n".join(f"processor\t: {i}\nmodel name\t: Example(R) Core(TM) 7  CPU\ncpu MHz\t\t: 1800.000\nphysical id\t: 0\ncore id\t\t: {i // 2}\nflags\t\t: fpu vmx sse2" for i in range(4))
put("proc/cpuinfo", threads + "\n")
put("proc/meminfo", "MemTotal:       16000000 kB\nMemFree:  1 kB\nMemAvailable:    12000000 kB\nBuffers: 100000 kB\nCached: 5000000 kB\nSwapTotal: 8000000 kB\nSwapFree: 7000000 kB")
many("proc/sys/kernel", hostname="anas-laptop", osrelease="6.12.0-test", arch="x86_64")
put("proc/uptime", "183845.12 99.0")
put("etc/os-release", 'NAME="Example"\nPRETTY_NAME="Example Linux 13"')
many("sys/class/dmi/id", sys_vendor="LENOVO", product_name="21CBS0", board_vendor="LENOVO", board_name="Default string", bios_vendor="LENOVO", bios_version="N3AET80W", bios_date="05/01/2025")
put("sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c", b"\x06\0\0\0\x01")
for i in range(4):
    many(f"sys/devices/system/cpu/cpu{i}/cpufreq", scaling_cur_freq=str(1200000 + i * 400000), cpuinfo_max_freq="4700000")
    pair = f"{i // 2 * 2}-{i // 2 * 2 + 1}"
    for k, (level, kind, size, shared) in enumerate([(1, "Data", "48K", pair), (1, "Instruction", "32K", pair), (2, "Unified", "1280K", pair), (3, "Unified", "12288K", "0-3")]):
        many(f"sys/devices/system/cpu/cpu{i}/cache/index{k}", level=str(level), type=kind, size=size, shared_cpu_list=shared)
pci = lambda slot, cls, v, d, driver="": many(f"sys/bus/pci/devices/{slot}", **{"class": "0x" + cls, "vendor": "0x" + v, "device": "0x" + d, "uevent": (f"DRIVER={driver}\n" if driver else "") + f"PCI_SLOT_NAME={slot}"})
pci("0000:00:02.0", "030000", "8086", "46a6", "i915"); pci("0000:00:14.3", "028000", "8086", "51f0", "iwlwifi"); pci("0000:01:00.0", "010802", "144d", "a80a", "nvme"); pci("0000:02:00.0", "ff0000", "1234", "abcd")

edid = bytearray(128); edid[1:7] = b"\xff" * 6; edid[8:10] = b"\x10\xac"; edid[17] = 31; edid[21:23] = bytes([60, 34])
edid[54], edid[56], edid[58], edid[59], edid[61] = 1, 0, 0xF0, 0x70, 0x80; edid[72:72 + 18] = b"\0\0\0\xfc\0DELL U2720Q\n "
many("sys/class/drm/card1/device", vendor="0x8086", device="0x46a6", uevent="DRIVER=i915\nPCI_SLOT_NAME=0000:00:02.0", gpu_busy_percent="7")
many("sys/class/drm/card1-HDMI-A-1", status="connected", edid=bytes(edid), modes="3840x2160")
many("sys/class/drm/card1-DP-1", status="disconnected", edid=b"", modes="")

many("sys/block/nvme0n1", size="1000215216", dev="259:0"); put("sys/block/nvme0n1/queue/rotational", "0")
many("sys/block/nvme0n1/device", model="Samsung SSD 980 PRO 512GB", serial="S5GXNX0SECRET")
many("sys/block/nvme0n1/nvme0n1p1", size="1000000000", partition="1", dev="259:1")
many("sys/block/nvme0n1/nvme0n1p1/holders/dm-0", dev="254:0"); put("sys/block/nvme0n1/nvme0n1p1/holders/dm-0/dm/name", "cryptroot")
many("sys/block/loop0", size="8")
put("proc/self/mountinfo", "29 1 254:0 / / rw - ext4 /dev/mapper/cryptroot rw\n30 1 254:0 /x /somewhere/else rw - ext4 /dev/mapper/cryptroot rw")

many("sys/class/net/wlan0", address="00:11:22:33:44:55", operstate="up"); many("sys/class/net/wlan0/statistics", rx_bytes="2500000000", tx_bytes="40000000"); put("sys/class/net/wlan0/wireless/x", "")
many("sys/class/net/wlan0/device", vendor="0x8086", device="0x51f0", uevent="DRIVER=iwlwifi")
many("sys/class/net/tun0", address="", operstate="unknown"); many("sys/class/net/lo", address="0", operstate="unknown")
many("sys/bus/usb/devices/usb1", idVendor="1d6b", idProduct="0002")
many("sys/bus/usb/devices/1-4", idVendor="046d", idProduct="c52b", manufacturer="Logitech", product="USB Receiver", speed="12", serial="USBSECRET"); put("sys/bus/usb/devices/1-4/1-4:1.0/uevent", "DRIVER=usbhid")
many("sys/class/power_supply/AC", type="Mains", online="1")
many("sys/class/power_supply/BAT0", type="Battery", manufacturer="SANYO", model_name="5B10W", capacity="81", status="Charging", energy_full="48000000", energy_full_design="57000000", cycle_count="214", power_now="15300000", voltage_now="12600000", technology="Li-poly", serial_number="BATSECRET")
many("sys/class/hwmon/hwmon0", name="coretemp", temp1_input="52500", temp1_label="Package id 0", temp2_input="49000")
many("sys/class/hwmon/hwmon1", name="thinkpad", fan1_input="2450", temp1_input="-3200")
