# bloody-de

A Linux desktop for Wayland written in the [Blood](https://blood-lang.org) programming language: login and lock screen, panel, desktop, on-screen keyboard, settings, file manager, terminal, text editor, calculator, image viewer, and managers for packages and Flatpak programs. It runs on the [labwc](https://labwc.github.io) compositor and speaks ten languages: English, Spanish, French, German, Brazilian Portuguese, Russian, Arabic, Hebrew, Simplified Chinese and Japanese.

![Files and the text editor in dark mode](site/shots/work-en.png)

**This is an early pre-release for trying out.** Do not rely on it for daily work or to protect sensitive data.

## Install

There are signed package repositories for Debian 13 and Arch Linux (x86_64). The steps are on **[yjlion.github.io/bloody-de](https://yjlion.github.io/bloody-de/#install)**, in all ten languages. Your current desktop stays installed; choose “Bloody” on your login screen.

The login screen is a separate package, `bloody-de-greeter`. It only takes over after `sudo bloody-greeter-setup`, and `sudo bloody-greeter-setup --undo` brings the old one back.

The managers for packages and Flatpak programs, `bloody-de-packages` and `bloody-de-flatpak`, are recommended on Debian and optional on Arch Linux.

Arch Linux does not start services by itself. The network and printer pages need `sudo systemctl enable --now NetworkManager cups`; first turn off any other network service you use.

## Shortcuts

| Keys | Action |
|---|---|
| Super | Menu with search |
| Super+L | Lock the screen |
| Super+E, Super+Enter | Files, terminal |
| Super+Space | Next keyboard layout |
| Super+K | On-screen keyboard |
| Super+Alt+S | Orca screen reader |
| Super+arrows | Move the window to a side, maximise, minimise |
| Alt+Tab, Alt+F4 | Next window, close window |
| Print | Screenshot |

## Known limits

**General**
- Blood is a pre-alpha language, and every program here is new. The lock screen's security has not been reviewed independently.
- Tested in virtual machines and containers only: no real touchscreens, Wi-Fi or Bluetooth adapters, printers, batteries or multiple displays.
- The translations are machine-made and need review by native speakers. Names of keyboard layouts are in English.
- x86_64 only.

**Desktop**
- The panel and the login controls appear on one display. Scaling uses whole steps. Display settings are applied at login and when changed, not when a display is plugged in.
- Emoji in colour are likely to stay blank.
- Company Wi-Fi (802.1X) and new VPNs need `nm-connection-editor`. Printers are added driverless only. Bluetooth has no file transfer.

**Accessibility and typing**
- Orca speaks our programs, but its own shortcuts work only while one of them is focused, and they need Xwayland.
- Volume sliders are announced as buttons, and other assistive programs cannot edit text fields directly.
- The on-screen keyboard opens by itself only in our programs, and not while fcitx5 is running.

**Programs**
- Files: hold Ctrl (copy) or Shift (move) before the drag begins; pressing them later changes nothing.
- Drives and servers need GVfs. SFTP and USB sticks, also encrypted ones, are tested; phones, cameras, Windows shares, WebDAV, FTP and NFS are not. An address of a Windows share must name the shared folder. The file dialogs of other programs wait if a server stops answering; Files does not.
- Servers and printers that announce themselves in the local network are found through Avahi. On Debian it is installed and runs by itself. On Arch, install `avahi` and `nss-mdns`, run `sudo systemctl enable --now avahi-daemon`, and add `mdns_minimal [NOTFOUND=return]` before `resolve` in the `hosts:` line of `/etc/nsswitch.conf`. SFTP is tested; finding printers is only tested with a stand-in. Settings → Network turns it off, and offers to let the answers through if firewalld blocks them.
- Terminal: right-to-left letters are joined, but lines stay left-to-right. Bold text is drawn by hand. Programs in it cannot use the clipboard.
- Packages: the search looks at names only, because searching descriptions takes PackageKit minutes on Debian. Updates are installed all together. PackageKit believes the computer is offline if something other than NetworkManager looks after the network, such as `ifupdown` or systemd-networkd; installing then fails with a message that says so.
- Flatpak programs: permissions are shown, not changed. Programs come from sources only, not from single files.
- Firewall: rich rules, forwarding and new zones need `firewall-config`. The page shows if firewalld is installed.
- Logs only shows entries; how long the journal keeps them is set in `journald.conf`.
- Editor: a row that mixes text directions is drawn in one colour. Printing leaves the page layout to CUPS.
- Image viewer: pictures above 4096 pixels a side are scaled down; no animation, AVIF or HEIC; SVG without filters or radial gradients.
- File dialogs opened by other programs are not attached to those programs' windows.

## Build and test

Everything runs in containers, so only Docker is needed:

```sh
build/images.sh wgpu      # once: the GPU library, from source
build/images.sh debian    # or arch: the builder image
build/dev.sh blood check
build/dev.sh blood test
tests/run.sh debian       # every program in a headless session
packaging/build.sh debian # packages in out/debian/packages
```

| Folder | Contents |
|---|---|
| `apps/` | the programs |
| `lib/` | shared parts: translations, look, XDG standards, D-Bus, login, keyboard, system services, the terminal, software |
| `locale/` | one message file per language; `tests/catalogs.py` checks them |
| `session/` | desktop entries, icons, wallpapers, login, portal and log reading files |
| `third_party/ui` | Blood's `ui` package with our changes; the same changes as a patch are in `third_party/patches` |
| `packaging/`, `site/` | packages, signed repositories and the web site |
| `tests/` | headless checks, and `vm.py` for a full login in a virtual machine |

A tag such as `v0.1.0` that matches `VERSION` builds, signs and publishes a release. Every package is signed with the key `23B5 F16B DDD2 D073 C170 77CB 2EAB 274F 8560 0654` ([public key](packaging/keys/bloody-de.asc)).

## Help wanted

Corrections to the translations are the easiest way to help: edit `locale/LANGUAGE.toml` or `site/text/LANGUAGE.toml` and open a pull request.

## Licence

MIT. `third_party/` keeps its own licences.
