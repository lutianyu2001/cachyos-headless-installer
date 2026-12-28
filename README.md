# cachyos-headless-installer

Installs a clean CachyOS onto one existing partition, unattended, from a running Linux system or a live one. It is
CachyOS's command-line installer with its menus and its disk partitioning taken out, run by the scripts in
`headless_install/` from a short settings file.

Only the partition you name is formatted. The partition table, the other partitions and the other systems' boot
files stay as they are, which each install checks. So does what the computer starts by default, unless you ask
otherwise.

## Requirements

* An x86_64 computer started in UEFI mode, whose disk has an EFI system partition and a partition to install onto.
* One of:
    * a running Linux with `podman` (the install runs in a CachyOS container);
    * a live system of a Debian-based distribution such as Linux Mint (`podman` is installed there by itself);
    * CachyOS's own live system (the installer is built and run directly).
* `lsblk`, `findmnt`, `blkid`, `sfdisk`, `efibootmgr` and `sudo`.
* A network connection.

## Usage

```sh
git clone https://github.com/lutianyu2001/cachyos-headless-installer.git
cd cachyos-headless-installer/headless_install
cp example.conf <CONFIG>
```

Put your values into `<CONFIG>`: the two partitions, the names, and what to install. Then:

```sh
./install-cachyos --check <CONFIG>    # shows what would be done, changes nothing
./install-cachyos <CONFIG>
```

The install asks for the password and for the passphrase of an encrypted disk when `<CONFIG>` leaves them empty, and
once before it formats (`--yes` skips that). After that it needs nobody.

Its output is kept in `headless_install/last-install.log`. An install that failed or was interrupted is run again
the same way.

```sh
./install-cachyos --clean    # removes the container image and the downloaded packages
```

## Settings

`example.conf` explains each setting. `example-beside-ubuntu.conf` is a filled-in one: CachyOS beside an Ubuntu that
goes on being the system the computer starts.

| Setting | Choices |
|-|-|
| `DESKTOP` | `kde`, `xfce`, `gnome`, `cinnamon`, `mate`, `lxqt`, `lxde`, `budgie`, `ukui`, `cosmic`, `hyprland`, `niri`, `mangowm`, `sway`, `wayfire`, `i3wm`, `qtile`, `bspwm`, `openbox`, `none` |
| `BOOT_LOADER` | `grub`, `systemd-boot`, `refind`, `limine` |
| `ROOT_FILE_SYSTEM` | `btrfs`, `xfs`, `ext4`, `f2fs`, `zfs` |
| `ENCRYPT_ROOT` | `yes`, `no` |
| `KERNELS` | one or more of CachyOS's kernels |
| `BOOT_ENTRY` | `last` (the computer goes on starting what it starts now), `first`, `none` |

Further settings add or leave out packages, keep the SSH host keys, add kernel parameters and add lines to
`/etc/fstab`, for a home directory that is kept.

## The Installer by Itself

`cachyos-installer --config <SETTINGS_JSON>` is what the scripts run. It installs onto partitions that exist and are
formatted already, as its JSON config says; `docs/config.md` describes that config, and `examples/` holds some.

Building it needs a C++23 compiler (GCC 14 or Clang 18), CMake and Ninja:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=None -DCMAKE_CXX_FLAGS='-O2 -DNDEBUG' -DENABLE_DEVENV=OFF
cmake --build build
```

## Testing

The scripts are tried on a disk image, which a virtual machine then starts:

```sh
cd headless_install
sudo ./make-test-disk <DIR>
./install-cachyos --yes <DIR>/test.conf
sudo ./boot-test-disk <DIR> <OVMF_CODE> <OVMF_VARS>
```

`make-test-disk <DIR> <SETTING>=<VALUE>...` tries other settings, and `test-live <DIR> <ISO> <OVMF_CODE> <OVMF_VARS>`
runs the install from a live system's ISO. They need `qemu-system-x86_64` and the firmware files of OVMF.

### Libraries used in this project

* [A modern formatting library](https://github.com/fmtlib/fmt) used for formatting strings, output and logging.
* [Fast C++ logging library](https://github.com/gabime/spdlog) used for logging process of the installer.
* [Parsing gigabytes of JSON per second](https://github.com/simdjson/simdjson) used for config deserialization.
* [Curl for People](https://github.com/libcpr/cpr) used for connection check and maybe in future fetching netinstall config from github.
