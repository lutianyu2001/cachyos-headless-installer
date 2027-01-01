# Settings

<p align="right">
    <strong>English</strong> | <a href="./zh_CN/settings.md">中文</a>
</p>

How to write the settings file that `cachyos-headless-installer` reads. Running the program is in the
[README](../README.md).

The file is TOML. Start from a copy of [`examples/settings.toml`](../examples/settings.toml), which holds every setting
with the value it has when left out, or from
[`examples/reuse-existing-system.toml`](../examples/reuse-existing-system.toml), a filled-in one. This is enough for an install:

```toml
root = "PARTUUID=<PARTUUID>"
esp = "PARTUUID=<PARTUUID>"
host_name = "<HOST_NAME>"
user_name = "<USER_NAME>"
```

What is missing of these four is asked for as the install starts, and so are the passwords.

## Table of Contents

- [Partitions](#partitions)
- [User](#user)
- [Language, Keyboard and Time](#language-keyboard-and-time)
- [Kernels and Desktop](#kernels-and-desktop)
- [Boot Loader](#boot-loader)
- [File System and Encryption](#file-system-and-encryption)
- [Firewall](#firewall)
- [Packages](#packages)
- [Network Connections](#network-connections)
- [SSH](#ssh)
- [Kernel Parameters and Other File Systems](#kernel-parameters-and-other-file-systems)
- [System Log](#system-log)
- [Kernel Crash Logs](#kernel-crash-logs)
- [Scripts](#scripts)
- [Several Settings Files](#several-settings-files)

## Partitions

List the partitions and their `PARTUUID`s:

```sh
lsblk -o NAME,SIZE,FSTYPE,LABEL,PARTUUID
```

| Setting | Value |
|-|-|
| `root` | the partition to install onto; **it is formatted** |
| `esp` | the EFI system partition; it only gets CachyOS's boot loader and recovery image |

Both have to be on one disk. A device such as `/dev/nvme0n1p5` does too.

### More Partitions

Format other partitions too, for a directory of the new system or as swap. They have to exist already, and may be on
another disk. **Everything on them is lost.**

```toml
[[partitions_to_format]]
partition = "PARTUUID=<PARTUUID>"
file_system = "ext4"
mount = "/home"

[[partitions_to_format]]
partition = "PARTUUID=<PARTUUID>"
file_system = "swap"
```

They go below all other settings, beside the [scripts](#scripts).

| Key | Value |
|-|-|
| `partition` | the partition, written as `root` is |
| `file_system` | `btrfs`, `xfs`, `ext4`, `f2fs`, `swap` or `encrypted-swap` |
| `mount` | the directory it is for; none with swap. Not `/boot`, `/etc`, `/usr` or another one the system starts from |
| `label` | the file system's label; not with `encrypted-swap` |
| `mount_options` | what it is mounted with, joined by commas |

The computer cannot hibernate to `encrypted-swap`. `encrypt_root` encrypts none of these partitions. One whose files
are kept goes into [`fstab`](#kernel-parameters-and-other-file-systems) instead.

## User

```toml
user_name = "alice"
full_name = "Alice"
password_hash = "<HASH>"
user_shell = "/usr/bin/zsh"
```

`openssl passwd -6` asks for a password and prints its `<HASH>`.

| Setting | Value | Left out |
|-|-|-|
| `full_name` | the name on the login screen | none |
| `password_hash` | the user's password, hashed | asked for |
| `root_password_hash` | root's password, hashed | the user's |
| `user_without_password` | `true`: the user has no password, and nothing asks for one, `sudo` neither | `false` |
| `autologin` | `true`: logged in without a password, to the first desktop; not when that is `cosmic` or `none` | `false` |
| `user_shell` | `/bin/bash`, `/usr/bin/zsh` or `/usr/bin/fish` | `/bin/bash` |
| `user_groups` | the groups the user is in. Without `wheel`, no `sudo` | `wheel`, `rfkill`, `sys`, `users`, `lp`, `video`, `network`, `storage`, `audio` |

## Language, Keyboard and Time

Chinese, with dates and numbers as the United States writes them, and a German keyboard without dead keys:

```toml
locale = "zh_CN.UTF-8"
numbers_dates_locale = "en_US.UTF-8"
keymap = "de"
keymap_variant = "nodeadkeys"
timezone = "America/New_York"
```

| Setting | Left out |
|-|-|
| `locale` | `en_US.UTF-8` |
| `numbers_dates_locale` | the same as `locale` |
| `keymap` | `us` |
| `keymap_variant` | the layout as it is |
| `second_keymap`, `second_keymap_variant` | no second layout |
| `keymap_switch` | `alt_shift_toggle` |
| `keyboard_model` | not set |
| `timezone` | `UTC` |
| `hardware_clock` | `utc` |

Two layouts, with Caps Lock to change between them:

```toml
keymap = "us"
second_keymap = "ru"
keymap_switch = "caps_toggle"
```

A session starts with the first. A layout without Latin letters that is the only one gets `us` before it.

The names of layouts, variants, models and switches, the last written without `grp:`:

```sh
localectl list-x11-keymap-layouts
localectl list-x11-keymap-variants <LAYOUT>
localectl list-x11-keymap-models
localectl list-x11-keymap-options | grep '^grp:'
```

On a computer that also starts Windows, set `hardware_clock = "local"`, or the two change each other's time.

## Kernels and Desktop

```toml
kernels = ["linux-cachyos", "linux-cachyos-lts"]
desktop = "kde"
```

- `kernels`: one or more of CachyOS's kernels. The first is started by default; rEFInd starts the newest instead.
- `desktop`: `kde`, `xfce`, `gnome`, `cinnamon`, `mate`, `lxqt`, `lxde`, `cosmic`, `hyprland`, `niri`,
  `mangowm`, `wayfire`, `i3wm`, `qtile`, `bspwm` or `openbox`. `none` gives a text login.

To switch between desktops on the login screen, list them. The first is the default. These go together:

- `["kde", "xfce"]`
- `["xfce", "kde"]`
- `["gnome", "xfce"]`
- `["niri", "kde"]`
- `["kde", "niri", "lxde"]`
- `["cosmic", "kde"]`
- `["kde", "cosmic"]`

CachyOS's own look comes with the first desktop that has one; the others may start as their projects ship them.

### Keyring

```toml
keyring = "gnome-keyring"
```

Where programs save passwords. Left out, they go into what the desktop comes with, which for KDE is KWallet.

| `keyring` | |
|-|-|
| `gnome-keyring` | the GNOME keyring; only with the desktop `kde` |
| `oo7` | oo7, a newer keyring for the same programs; only with `kde` as the only desktop |

With either, the passwords of KDE's own programs go there too, and a home directory that is kept goes on using those
saved in the GNOME keyring by another desktop. `oo7` copies them into files of its own the first time: what it saves
later is not seen by a system that still uses the GNOME keyring. Logging in with the password opens the keyring; with
`autologin` it asks for its password when a program first needs it.

## Boot Loader

```toml
boot_loader = "grub"
boot_entry = "last"
```

| `boot_loader` | |
|-|-|
| `grub` | keeps the kernels in the root partition |
| `systemd-boot`, `limine` | keep the kernels in the EFI system partition, which needs room for them |
| `refind` | the same, and is started only through a boot entry or another boot menu |

| `boot_entry` | |
|-|-|
| `last` | the computer goes on starting what it starts now |
| `first` | the computer starts CachyOS |
| `none` | the firmware gets no entry: CachyOS is started from another system's boot menu |

`list_other_systems = true` lists the other systems of this computer in GRUB's menu: Windows, and any Linux. One whose
root is encrypted or in a subvolume of btrfs is started through its own boot loader, so its own menu comes next, and is
listed only when that boot loader is in the EFI system partition `esp` names.

With a desktop, the boot menu also offers CachyOS's recovery image, which restores snapshots of btrfs. It takes about
80 MiB of the EFI system partition; `excluded_packages = ["cachyos-recovery"]` leaves it out. A later update of that
package adds a boot entry for the image, last in the boot order.

## File System and Encryption

```toml
root_file_system = "btrfs"
encrypt_root = true
```

- `root_file_system`: `btrfs`, `xfs`, `ext4`, `f2fs` or `zfs`. The boot menus can start
  snapshots of `btrfs`, but for systemd-boot's. `zfs` needs its kernel module where the install is run.
- `encrypt_root`: the passphrase is typed each time the computer starts. Not with `zfs` and `grub` together.
- `encryption_passphrase`: asked for when left out. At least 8 characters with `zfs`.
- `root_uuid`: the new file system's UUID. Left out, the partition keeps the one it has, and other systems' boot menus
  that name it go on working. Not with `zfs`.
- `root_mount_options`: what the root file system is mounted with. Not with `zfs`.

Subvolumes of btrfs other than CachyOS's:

```toml
root_mount_options = "noatime,compress=zstd:3"
btrfs_subvolumes = [
  { name = "@", mount = "/" },
  { name = "@home", mount = "/home" },
  { name = "@log", mount = "/var/log" },
]
```

The one for `/` is always `@`. Its snapshots leave out what the other subvolumes hold.

## Firewall

| Setting | Value | Left out |
|-|-|-|
| `firewall` | `ufw`, `firewalld` or `none` | `ufw` |
| `firewall_incoming` | what happens to a connection that no rule is about: `deny` or `allow` | `deny` |
| `firewall_allow` | the rules for what is let in | none |
| `firewall_deny` | the rules for what is refused | none |

With `deny`, KDE Connect is still let in with the desktop `kde`, and so are the [ports for SSH](#ssh). firewalld
lets port 22 in even without a server.

Let everything in but one port:

```toml
firewall = "firewalld"
firewall_incoming = "allow"
firewall_deny = ["445/tcp"]
```

Refuse everything but some ports:

```toml
firewall_allow = ["22/tcp", "8000-8100/udp"]
```

### Rules

A rule that says more than a port goes in braces, on one line.

A name and a description, which the firewall shows:

```toml
firewall_allow = [
  { name = "web", description = "The test server", ports = ["80/tcp", "3000-3999/tcp"] },
]
```

Only from some addresses:

```toml
firewall_allow = [
  { ports = "5432/tcp", from = ["192.168.0.0/24", "fd00::/64"] },
]
```

Only to one address of this computer:

```toml
firewall_allow = [
  { ports = "6000/tcp", to = "192.168.0.5" },
]
```

Everything from one address:

```toml
firewall_allow = [
  { from = "192.168.0.7" },
]
```

A protocol without ports:

```toml
firewall_allow = [
  { protocols = ["esp", "ah"] },
]
```

A limit on new connections, with ufw:

```toml
firewall_allow = [
  { ports = "22/tcp", limit = true },
]
```

With firewalld:

```toml
firewall_allow = [
  { ports = "22/tcp", limit = "10/m" },
]
```

Refuse at once, where the other computer would otherwise wait for an answer:

```toml
firewall_deny = [
  { ports = "445/tcp", reject = true },
]
```

| Key | Value |
|-|-|
| `ports` | `<PORT>/<PROTOCOL>` or `<FIRST>-<LAST>/<PROTOCOL>`. The protocol is `tcp` or `udp`, with firewalld also `sctp` or `dccp` |
| `protocols` | with ufw `ah`, `esp`, `gre`, `vrrp`, and for IPv4 `igmp` and `ipv6`; with firewalld any in `/etc/protocols` |
| `from`, `to` | IPv4 or IPv6 addresses or networks |
| `limit` | only in `firewall_allow`. ufw: `true`, 5 connections in 30 seconds from one address. firewalld: `<NUMBER>/<UNIT>` from all addresses together, the unit `s`, `m`, `h` or `d`; 5 may come at once |
| `reject` | only in `firewall_deny`: `true` |
| `name` | up to 64 letters, digits, `-` and `_`, a letter first. Not the name of a service the firewall knows already, such as `ssh` or `http` |
| `description` | one line; needs a `name` |

`ports`, `protocols`, `from` and `to` take one value or a list. A rule with neither `ports` nor `protocols` is about
everything, and with firewalld has no `name`.

### Which Rule Counts

When several rules are about one connection:

1. the one with the narrower `from`;
2. then the one with the narrower `to`;
3. then the one that refuses.

So a port can be open to one network but for one computer in it:

```toml
firewall_allow = [{ ports = "5432/tcp", from = "192.168.0.0/24" }]
firewall_deny = [{ ports = "5432/tcp", from = "192.168.0.66" }]
```

## Packages

```toml
additional_package_groups = ["Printing-Support"]
additional_packages = ["neovim", "podman"]
excluded_packages = ["cachyos-fish-config"]
```

- `additional_package_groups`: groups that the graphical installer's page "Additional packages" leaves unticked, such
  as `Printing-Support`, `Support for HP Printer/Scanner` or `Accessibility Tools`.
- `additional_packages`: more packages from CachyOS's repositories.
- `excluded_packages`: packages that would be installed and are left out.
- `install_drivers`: `false` adds no drivers for this computer's hardware, such as NVIDIA's.
- `update_reminders`: `false` leaves out `cachy-update`, which tells of updates.
- `package_lists`: lists of packages and services in place of CachyOS's
  [`net-profiles.toml`](https://github.com/CachyOS/New-Cli-Installer/blob/master/net-profiles.toml), in the same form:
  an address, or a file named from where the settings file is.

`additional_packages` and `excluded_packages` do not take `ufw` and `firewalld`: `firewall` chooses between them.

## Network Connections

Take along the connections NetworkManager has saved on the system the install is run from, with the passwords of
wireless networks:

```toml
copy_network_connections = true
```

## SSH

### Ports

Start an SSH server for each port with the computer, and let the ports through the firewall:

```toml
ssh_ports = [22, 2222]
```

They are separate services: `sshd.service` for the first port, `sshd-port-2222.service` for the second. Stopping or
restarting one leaves the other running. All of them read `/etc/ssh/sshd_config`.

One server on several ports is a list in the list:

```toml
ssh_ports = [[22, 2222], 120]
```

A port that a [rule](#rules) of yours is about is left to that rule, for example to let it in from one network alone:

```toml
ssh_ports = 22
firewall_allow = [{ ports = "22/tcp", from = "192.168.0.0/24" }]
```

Left out, a server is started only with `ssh_authorized_keys`, on port 22.

### Public Keys

Log in over SSH with a key:

```toml
ssh_authorized_keys = "<PUBLIC_KEY_FILE>"
```

The value is a file or the key itself (`ssh-ed25519 ...`); several go on a line each, between `"""`.

### Host Keys

Keep the keys this computer has now, so that other computers go on recognising it. Put the private keys in a file:

```sh
sudo sh -c 'umask 077; cat /etc/ssh/ssh_host_*_key > <KEY_FILE>'
```

```toml
ssh_host_keys = "<KEY_FILE>"
```

A relative path starts from where the settings file is. Several files go on a line each, between `"""`. Left out, the
system gets new keys.

## Kernel Parameters and Other File Systems

```toml
kernel_parameters = "pci=realloc"
fstab = """
UUID=<UUID> /home btrfs subvol=/@home,defaults,noatime 0 0
"""
```

- `kernel_parameters`: added to the kernel's command line.
- `fstab`: lines added to `/etc/fstab`, for a data disk or a home directory that is kept, whose files have to belong
  to the user id 1000.

## System Log

```toml
system_log_max_size = "8G"
```

How much of the disk the system log, which `journalctl` shows, may take before its oldest entries are deleted. `M`
stands for MiB, `G` for GiB. Left out, it is what CachyOS sets, 50 MiB.

## Kernel Crash Logs

```toml
save_kernel_crash_logs = true
```

When the kernel crashes, its last messages are kept in the mainboard's firmware, also when the disk is what failed.
The next start moves them to `/var/lib/systemd/pstore`:

```sh
sudo find /var/lib/systemd/pstore -name dmesg.txt
```

A computer that freezes before the kernel can react leaves none. Left out, nothing is kept.

## Scripts

```toml
[[scripts]]
when = "download"
run = "fetch-theme.sh"

[[scripts]]
when = "end"
run = "set-up-theme.sh"
```

Programs of your own that the install runs, in the order they are written. In TOML, everything below a `[[scripts]]`
belongs to that script, so they go at the end of the file, below all other settings.

- `run`: the file, named from where the settings file is. Its first line names what runs it, such as `#!/bin/sh`.
- `when`: at which point it runs, always as root:

| `when` | Where it runs | When |
| --- | --- | --- |
| `download` | on the system the installer was started from, in the directory of the script | after everything else is downloaded, before anything is formatted |
| `packages` | in the new system | after its packages and the user are there, before its initial ramdisk and boot loader are made |
| `end` | in the new system | after everything else |

Only `download` has the internet: what the other scripts need is downloaded there, into the directory
`$SCRIPT_FILES`, which all of them see. `$SCRIPT_WHEN` holds the script's `when`, so one file can serve several.
In the new system no service is running: `systemctl enable` works, `systemctl start` does not.

A script that fails ends the install. After one for `download` nothing was changed yet; after the others the new system
is not finished, and the install can be run again. Every run with a connection to the internet runs those for
`download` again, also when their files are there already.

[`recovery-network.sh`](../examples/recovery-network.sh) is an example: it gives CachyOS's recovery image, which has
no drivers for network cards, the network. A cable works by itself; for Wi-Fi, press Ctrl+Alt+F2 in the recovery image,
which opens `iwctl`. The beginning of the script says what to type there and which cards it knows.

## Several Settings Files

A file takes the values it leaves out from the files it extends:

```toml
extends = ["laptop.toml", "common.toml"]
host_name = "cachy"
```

Where both set something, `laptop.toml` counts. A list such as `firewall_allow` is replaced whole, not added to.
Relative paths start from where the file that extends them is.
