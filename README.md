# cachyos-headless-installer

Installs a clean CachyOS onto one existing partition, unattended, from a running Linux system or a live one. It is
one program: CachyOS's command-line installer without its menus and its disk partitioning, told what to install by
a short settings file.

Only the partition you name is formatted. The partition table, the other partitions and the other systems' boot
files stay as they are, which each install checks. So does what the computer starts by default, unless you ask
otherwise.

## Requirements

* An x86_64 computer started in UEFI mode, whose disk has an EFI system partition and a partition to install onto.
* A Linux system running on it, installed or live, with `lsblk`, `findmnt`, `blkid`, `sfdisk`, `efibootmgr`,
  `mount` and `tar`.
* A network connection.

Anywhere but on CachyOS's own live system, the install downloads CachyOS's root file system (437 MB) and unpacks it
into `/var/tmp`, on a live system into memory. It takes 1.3 GB there and is removed when the install ends.

## Installation

Building the program needs `podman` or Docker:

```sh
git clone https://github.com/lutianyu2001/cachyos-headless-installer.git
podman build --output <DIR> cachyos-headless-installer
```

This leaves `cachyos-headless-installer` in `<DIR>`: one file, which runs on any x86_64 Linux system. With Docker:
`docker build -f cachyos-headless-installer/Containerfile --output <DIR> cachyos-headless-installer`.

## Usage

Copy [`examples/settings.toml`](examples/settings.toml), which explains each setting, and put in your values. Then:

```sh
sudo ./cachyos-headless-installer --check <SETTINGS>    # shows what would be done, changes nothing
sudo ./cachyos-headless-installer <SETTINGS>
```

```text
==> Checking the settings and the partitions
==> What the install will do
  -> format and install onto: `/dev/nvme0n1p5` (100G, now: btrfs, CachyOS)
  -> as: `btrfs`
  -> boot loader (`grub`) into: `/dev/nvme0n1p1` (EFI system partition), and as `EFI/Boot/bootx64.efi`
  -> boot entry of the firmware: none is added or changed
  -> left as it is: everything else on `/dev/nvme0n1`
  -> the system: desktop `kde`, `linux-cachyos`, `linux-cachyos-lts`, `zh_CN.UTF-8`, `America/New_York`, host `cachy`, user `alice` (`/usr/bin/zsh`)
  -> SSH host keys: the 3 given
```

The install asks for what `<SETTINGS>` leaves out, shows this plan and asks whether to go on. It then names the
partition it is about to format and asks once more. After that it needs nobody. `--yes` installs without the two
questions.

Its output is kept in `/var/log/cachyos-headless-installer.log`. An install that failed or was interrupted is run
again the same way; `--cache-dir <DIR>` keeps what was downloaded for the next run.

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

Further settings add or leave out packages, keep the SSH host keys, add kernel parameters and add lines to
`/etc/fstab`, for a home directory that is kept.

## Testing

The unit tests are built with `-DCOS_INSTALLER_BUILD_TESTS=ON` and run by `ctest`. A whole install is tried on a
disk image, which a virtual machine then starts:

```sh
sudo tests/vm/make-test-disk <DIR> <INSTALLER>
sudo <INSTALLER> --yes <DIR>/test.toml
sudo tests/vm/boot-test-disk <DIR> <OVMF_CODE> <OVMF_VARS>
```

`make-test-disk <DIR> <INSTALLER> <SETTING>=<VALUE>...` tries other settings, `test-questions <DIR> <INSTALLER>`
goes through what the install asks, and `test-live <DIR> <ISO> <OVMF_CODE> <OVMF_VARS>` runs the install from a
live system's ISO. They need `qemu-system-x86_64`, the firmware files of OVMF and `podman`.

### Libraries used in this project

* [A modern formatting library](https://github.com/fmtlib/fmt) used for formatting strings, output and logging.
* [Fast C++ logging library](https://github.com/gabime/spdlog) used for logging process of the installer.
* [Parsing gigabytes of JSON per second](https://github.com/simdjson/simdjson) used for config deserialization.
* [Curl for People](https://github.com/libcpr/cpr) used for connection check and maybe in future fetching netinstall config from github.
