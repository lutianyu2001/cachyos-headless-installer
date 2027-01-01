# cachyos-headless-installer

<p align="right">
    <strong>English</strong> | <a href="./README/README_CN.md">中文</a>
</p>

[![License](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)
[![Release](https://img.shields.io/github/v/release/lutianyu2001/cachyos-headless-installer)](https://github.com/lutianyu2001/cachyos-headless-installer/releases)

A utility that installs a clean CachyOS onto one existing partition, unattended, from a running Linux system or a
live one.

## Table of Contents

- [Features](#features)
- [Prerequisites](#prerequisites)
- [Installation](#installation)
- [Usage](#usage)
- [Settings](#settings)
- [Testing](#testing)
- [Compatibility](#compatibility)
- [Credits](#credits)
- [Disclaimer](#disclaimer)
- [License](#license)

```sh
sudo ./cachyos-headless-installer --check <SETTINGS>
```

```text
==> Checking the settings and the partitions
==> What the install will do
  -> format and install onto: /dev/nvme0n1p5 (100G, now: btrfs, CachyOS)
  -> as: btrfs
  -> boot loader (grub) into: /dev/nvme0n1p1 (EFI system partition), and as "EFI/Boot/bootx64.efi"
  -> CachyOS's recovery image into: /dev/nvme0n1p1, about 80 MiB
  -> boot entry of the firmware: none is added or changed
  -> left as it is: everything else on "/dev/nvme0n1"
  -> the system: desktop kde, linux-cachyos, linux-cachyos-lts, zh_CN.UTF-8, America/New_York, host cachy, user alice (/usr/bin/zsh)
  -> firewall: ufw, which refuses a connection that no rule is about
  -> SSH host keys: the 3 given
```

## Features

- Formats only the partitions you name
- Leaves the partition table, the other partitions and the other systems' boot files as they are, and checks it
- One static program for any x86_64 Linux system, installed or live
- Asks everything before it starts, or nothing with `--yes`
- Downloads everything before it formats, and installs without a network
- Installs on a computer without internet from files downloaded elsewhere
- Settings files that extend one another
- GRUB, systemd-boot, rEFInd or Limine
- btrfs, XFS, ext4, F2FS or ZFS, encrypted or not
- Partitions of their own for `/home`, swap and others
- CachyOS's desktops except Budgie, Sway and UKUI, or none; some of them together
- ufw or firewalld, set up with your own rules, or no firewall

## Prerequisites

- An x86_64 computer started in UEFI mode, whose disk has an EFI system partition and a partition to install onto
- A Linux system running on it, with `lsblk`, `findmnt`, `blkid`, `sfdisk`, `efibootmgr`, `mount` and `tar`
- An internet connection, or [files downloaded before](#installing-without-internet)

The downloaded files take about 3.2 GB with KDE. Anywhere but on CachyOS's own live system, the install also takes
1.2 GB in `/var/tmp` until it ends, on a live system in memory.

## Installation

### From a Release (Recommended)

Download `cachyos-headless-installer-<VERSION>-linux-x86_64` from the
[releases](https://github.com/lutianyu2001/cachyos-headless-installer/releases), then:

```sh
mv cachyos-headless-installer-<VERSION>-linux-x86_64 cachyos-headless-installer
chmod +x cachyos-headless-installer
```

### Building from Source

With `podman`:

```sh
git clone https://github.com/lutianyu2001/cachyos-headless-installer.git
podman build --output <DIR> cachyos-headless-installer
```

With Docker:

```sh
docker build -f cachyos-headless-installer/Containerfile --output <DIR> cachyos-headless-installer
```

Either leaves `cachyos-headless-installer` in `<DIR>`.

## Usage

```text
cachyos-headless-installer [--check | --download-only | --yes] [--download-dir <DIR>] <SETTINGS>
```

- `<SETTINGS>` **[Required]**
    - The settings of the install, a TOML file: see [Settings](#settings)
- `--check`
    - Checks the settings and the partitions and shows the plan; changes nothing
- `--yes`
    - Downloads and installs without asking
- `--download-only`
    - Downloads what the install needs and installs nothing
- `--any-computer`
    - With `--download-only`, downloads for computers with other hardware too
- `--download-dir <DIR>` (default: `cachyos_downloads` beside the program)
    - Where the downloaded files go and are looked for
- `--licenses`
    - Prints the licences of the program and of the libraries built into it

Recommended order:

1. Look at the plan:

   ```sh
   sudo ./cachyos-headless-installer --check <SETTINGS>
   ```

2. Install:

   ```sh
   sudo ./cachyos-headless-installer <SETTINGS>
   ```

It shows the plan and asks whether to install or only to download, then for the passwords, and once more before it
formats the partitions it names.

Ctrl+C pauses the download. From there it goes on, ends and keeps the files for another run, or ends and deletes them.
Once the partition is being formatted, an interrupted install has to be run again.

The output is kept in `/var/log/cachyos-headless-installer.log`.

### Installing without Internet

1. On a computer with internet, download with the settings of the other one:

   ```sh
   sudo ./cachyos-headless-installer --download-only --any-computer <SETTINGS>
   ```

2. Copy the program, `<SETTINGS>` and `cachyos_downloads` into one directory on the other computer, or onto a USB
   drive.

3. Install there:

   ```sh
   sudo ./cachyos-headless-installer <SETTINGS>
   ```

Settings that name other packages (`desktop`, `kernels`, `additional_packages` and the like) need a new download.

## Settings

Start from a copy of [`examples/settings.toml`](examples/settings.toml).
[`examples/reuse-existing-system.toml`](examples/reuse-existing-system.toml) is a filled-in file: CachyOS beside an existing
Linux, whose home directory, swap file and SSH host keys it uses too.

| Setting | Choices |
|-|-|
| `desktop` | `kde`, `xfce`, `gnome`, `cinnamon`, `mate`, `lxqt`, `lxde`, `cosmic`, `hyprland`, `niri`, `mangowm`, `wayfire`, `i3wm`, `qtile`, `bspwm`, `openbox`, `none`, or [some of them together](docs/settings.md#kernels-and-desktop), the default first |
| `boot_loader` | `grub`, `systemd-boot`, `refind`, `limine` |
| `root_file_system` | `btrfs`, `xfs`, `ext4`, `f2fs`, `zfs` |
| `encrypt_root` | `true`, `false` |
| `kernels` | one or more of CachyOS's kernels |
| `boot_entry` | `last` (the computer goes on starting what it starts now), `first`, `none` |
| `firewall` | `ufw`, `firewalld`, `none` |
| `firewall_incoming` | `deny` (connections that no rule is about are refused), `allow` |

[`docs/settings.md`](docs/settings.md) explains every setting with examples: the firewall's rules, packages, SSH host
keys, a home directory that is kept, scripts of your own, and settings shared by several files.

## Testing

The unit tests:

```sh
podman build --target test .
```

A whole install is tried on a disk image, which a virtual machine then starts:

```sh
sudo tests/vm/make-test-disk <DIR> <INSTALLER>
sudo <INSTALLER> --yes <DIR>/test.toml
sudo tests/vm/boot-test-disk <DIR> <OVMF_CODE> <OVMF_VARS>
```

| Command | Description |
|-|-|
| `make-test-disk <DIR> <INSTALLER> <SETTING>=<VALUE>...` | tries other settings |
| `test-questions <DIR> <INSTALLER>` | goes through what the install asks |
| `test-live <DIR> <ISO> <OVMF_CODE> <OVMF_VARS>` | runs the install from a live system's ISO |

They need `qemu-system-x86_64`, the firmware files of OVMF and `podman`.

## Compatibility

Tested on:

- Ubuntu 24.04, installed
- Linux Mint 27 (Cinnamon), live
- CachyOS 261123, live

Each installed onto a disk image, which QEMU then started with OVMF. From Ubuntu, every boot loader and every file
system was installed and started, with LUKS and with ZFS encryption among them.

## Credits

- [New-Cli-Installer](https://github.com/CachyOS/New-Cli-Installer), CachyOS's command-line installer, which this
  program is built on
- [fmt](https://github.com/fmtlib/fmt), [spdlog](https://github.com/gabime/spdlog),
  [toml++](https://github.com/marzer/tomlplusplus), [yaml-cpp](https://github.com/jbeder/yaml-cpp),
  [RapidJSON](https://github.com/Tencent/rapidjson),
  [CTRE](https://github.com/hanickadot/compile-time-regular-expressions) and [cpr](https://github.com/libcpr/cpr)
- [aria2l](https://github.com/lutianyu2001/aria2l), which downloads the packages

## Disclaimer

This project is not affiliated with, endorsed by, or sponsored by CachyOS or its maintainers. "CachyOS" refers to the software developed by the CachyOS team (https://cachyos.org) and is referenced here solely for descriptive purposes.

## License

Copyright 2026 Tianyu (Sky) Lu

Except for the third-party code listed below, this repository is 
licensed under the GNU General Public License, Version 3 (the "License"); 
you can redistribute and/or modify these files under the terms of the 
License, either version 3 of the License, or (at your option) any later 
version. You may obtain a copy of the License at

```plaintext
https://www.gnu.org/licenses/gpl-3.0.html
```

This program is distributed in the hope that it will be useful, but
WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the License
for more details.

### Third-Party Code

This repository includes the following third-party code, which remains under its respective original licenses:

| Code | Included As | License | Copyright | Modified |
|------|-------------|---------|-----------|----------|
| [New-Cli-Installer](https://github.com/CachyOS/New-Cli-Installer) | Forked from | [GPL-3.0-only](LICENSES/New-Cli-Installer-GPL-3.0-only.txt) | Copyright (C) 2022-2024 Vladislav Nepogodin | Yes |
| [CPM.cmake](https://github.com/cpm-cmake/CPM.cmake) | Copied into `cmake/CPM.cmake` | [MIT](LICENSES/CPM.cmake-MIT.txt) | Copyright (c) 2019-2022 Lars Melchior and contributors | No |

All other code in this repository, including changes made to the code 
above, is licensed under the GNU General Public License, Version 3. The commit history of 
this repository, together with snippets and file headers marked in the 
source files, identifies which code belongs to which project. Files that 
contain code from more than one project are subject to all applicable 
licenses. Contributions to this repository are accepted only under the 
GNU General Public License, Version 3 ("inbound = outbound" principle).
