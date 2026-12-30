# cachyos-headless-installer

<p align="right">
    <strong>English</strong> | <a href="./README/README_CN.md">中文</a>
</p>

[![License](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)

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
  -> boot entry of the firmware: none is added or changed
  -> left as it is: everything else on "/dev/nvme0n1"
  -> the system: desktop kde, linux-cachyos, linux-cachyos-lts, zh_CN.UTF-8, America/New_York, host cachy, user alice (/usr/bin/zsh)
  -> firewall: ufw, which refuses a connection that no rule is about
  -> SSH host keys: the 3 given
```

## Features

- Formats only the partition you name
- Leaves the partition table, the other partitions and the other systems' boot files as they are, and checks it
- One static program for any x86_64 Linux system, installed or live
- Asks everything before it starts, or nothing with `--yes`
- Settings files that extend one another
- GRUB, systemd-boot, rEFInd or Limine
- btrfs, XFS, ext4, F2FS or ZFS, encrypted or not
- Any desktop of CachyOS's installer, or none
- ufw or firewalld, set up with your own rules, or no firewall

## Prerequisites

- An x86_64 computer started in UEFI mode, whose disk has an EFI system partition and a partition to install onto
- A Linux system running on it, with `lsblk`, `findmnt`, `blkid`, `sfdisk`, `efibootmgr`, `mount` and `tar`
- A network connection

Anywhere but on CachyOS's own live system, the install downloads CachyOS's root file system (437 MB) and unpacks it
into `/var/tmp`, on a live system into memory. It takes 1.3 GB there and is removed when the install ends.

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
cachyos-headless-installer [--check | --yes] [--cache-dir <DIR>] <SETTINGS>
```

- `<SETTINGS>` **[Required]**
    - The settings of the install, a TOML file: a copy of [`examples/settings.toml`](examples/settings.toml), which
      explains each setting
- `--check`
    - Checks the settings and the partitions and shows the plan; changes nothing
- `--yes`
    - Installs without asking
- `--cache-dir <DIR>`
    - Keeps what is downloaded in `<DIR>` for another run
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

The install asks for what `<SETTINGS>` leaves out and for the passwords, shows the plan and asks whether to go on.
It then names the partition it is about to format and asks once more.

Its output is kept in `/var/log/cachyos-headless-installer.log`. An install that failed or was interrupted is run
again the same way.

## Settings

[`examples/reuse-existing-system.toml`](examples/reuse-existing-system.toml) is a filled-in file: CachyOS beside an existing
Linux, whose home directory, swap file and SSH host keys it uses too.

| Setting | Choices |
|-|-|
| `desktop` | `kde`, `xfce`, `gnome`, `cinnamon`, `mate`, `lxqt`, `lxde`, `budgie`, `ukui`, `cosmic`, `hyprland`, `niri`, `mangowm`, `sway`, `wayfire`, `i3wm`, `qtile`, `bspwm`, `openbox`, `none` |
| `boot_loader` | `grub`, `systemd-boot`, `refind`, `limine` |
| `root_file_system` | `btrfs`, `xfs`, `ext4`, `f2fs`, `zfs` |
| `encrypt_root` | `true`, `false` |
| `kernels` | one or more of CachyOS's kernels |
| `boot_entry` | `last` (the computer goes on starting what it starts now), `first`, `none` |
| `firewall` | `ufw`, `firewalld`, `none` |
| `firewall_incoming` | `deny` (connections that no rule is about are refused), `allow` |

Further settings add or leave out packages, keep the SSH host keys, add kernel parameters and add lines to
`/etc/fstab`, for a home directory that is kept.

The firewall's rules name ports or protocols, and may limit them to some addresses:

```toml
firewall_allow = [
  "22/tcp",
  { name = "database", description = "For the home network", ports = "5432/tcp", from = "192.168.0.0/24" },
]
firewall_deny = [{ ports = "445/tcp", reject = true }]
```

A settings file can take its values from others:

```toml
extends = ["laptop.toml", "common.toml"]
host_name = "cachy"
```

Its own values replace theirs, and those of `laptop.toml` replace those of `common.toml`. Each file is named from
where the file that extends it is.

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
