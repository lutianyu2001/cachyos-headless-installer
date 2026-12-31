# cachyos-headless-installer

<p align="right">
    <a href="../README.md">English</a> | <strong>中文</strong>
</p>

[![License](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)
[![Release](https://img.shields.io/github/v/release/lutianyu2001/cachyos-headless-installer)](https://github.com/lutianyu2001/cachyos-headless-installer/releases)

一个工具，可在运行中的 Linux 系统或 Live 系统上运行，能以无人值守的方式将干净的 CachyOS 安装到一个现有分区上。

## 目录

- [功能特性](#功能特性)
- [前提条件](#前提条件)
- [安装](#安装)
- [用法](#用法)
- [设置](#设置)
- [测试](#测试)
- [兼容性](#兼容性)
- [致谢](#致谢)
- [免责声明](#免责声明)
- [许可证](#许可证)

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

## 功能特性

- 仅格式化你指定的分区
- 保持分区表、其他分区和其他系统的启动文件不变，并会对此进行检查
- 单个静态程序，适用于任何 x86_64 Linux 系统，无论已安装还是 Live
- 开始安装前会询问所有事项，使用 `--yes` 时则不询问任何事项
- 设置文件之间可以相互扩展
- 支持 GRUB、systemd-boot、rEFInd 或 Limine
- 支持 btrfs、XFS、ext4、F2FS 或 ZFS，加密与否均可
- 支持 CachyOS 除 Budgie、Sway 和 UKUI 以外的桌面环境，也可以不安装；其中几种可以一起安装
- 支持 ufw 或 firewalld，并按你给出的规则配置，也可不安装防火墙

## 前提条件

- 一台以 UEFI 模式启动的 x86_64 计算机，其磁盘上有一个 EFI 系统分区和一个用于安装的分区
- 其上运行着一个 Linux 系统，且可以使用 `lsblk`、`findmnt`、`blkid`、`sfdisk`、`efibootmgr`、`mount` 和 `tar`
- 网络连接

除 CachyOS 自带的 Live 系统外，安装过程会下载 CachyOS 的根文件系统（437 MB），并将其解压到 `/var/tmp`；如果运行环境是 Live 系统，则解压到内存。解压后占用 1.3 GB，安装结束后会被删除。

## 安装

### 从 Release 安装（推荐）

从 [Releases 页面](https://github.com/lutianyu2001/cachyos-headless-installer/releases)下载 `cachyos-headless-installer-<VERSION>-linux-x86_64`，然后运行：

```sh
mv cachyos-headless-installer-<VERSION>-linux-x86_64 cachyos-headless-installer
chmod +x cachyos-headless-installer
```

### 从源码构建

使用 `podman`：

```sh
git clone https://github.com/lutianyu2001/cachyos-headless-installer.git
podman build --output <DIR> cachyos-headless-installer
```

使用 Docker：

```sh
docker build -f cachyos-headless-installer/Containerfile --output <DIR> cachyos-headless-installer
```

两种方式都会在 `<DIR>` 中留下 `cachyos-headless-installer`。

## 用法

```text
cachyos-headless-installer [--check | --yes] [--cache-dir <DIR>] <SETTINGS>
```

- `<SETTINGS>` **[必填]**
    - 安装设置保存在一个 TOML 文件中。参见[设置](#设置)
- `--check`
    - 检查设置和分区，显示安装计划，不做任何改动
- `--yes`
    - 不进行询问，直接安装
- `--cache-dir <DIR>`
    - 将下载的内容保存在 `<DIR>` 中，供再次运行使用
- `--licenses`
    - 输出本程序及其内置的各个库的许可证

建议按以下顺序操作：

1. 查看安装计划：

   ```sh
   sudo ./cachyos-headless-installer --check <SETTINGS>
   ```

2. 执行安装：

   ```sh
   sudo ./cachyos-headless-installer <SETTINGS>
   ```

安装程序会询问 `<SETTINGS>` 中未填写的设置和密码，显示安装计划，并询问是否继续。随后，它会指明即将格式化的分区，并再次询问。

安装程序的输出保存在 `/var/log/cachyos-headless-installer.log` 中。如果安装失败或被中断，按同样的方式重新运行即可。

## 设置

先复制一份 [`examples/settings.toml`](../examples/settings.toml)，再在副本中填写。
[`examples/reuse-existing-system.toml`](../examples/reuse-existing-system.toml) 则是一份填写完整的文件：CachyOS 与已有的 Linux 系统并存，并复用其家目录、swap 文件和 SSH 主机密钥。

| 设置项 | 可选值 |
|-|-|
| `desktop` | `kde`, `xfce`, `gnome`, `cinnamon`, `mate`, `lxqt`, `lxde`, `cosmic`, `hyprland`, `niri`, `mangowm`, `wayfire`, `i3wm`, `qtile`, `bspwm`, `openbox`, `none`，或[其中几种的组合](../docs/zh_CN/settings.md#内核与桌面)，第一个为默认 |
| `boot_loader` | `grub`, `systemd-boot`, `refind`, `limine` |
| `root_file_system` | `btrfs`, `xfs`, `ext4`, `f2fs`, `zfs` |
| `encrypt_root` | `true`, `false` |
| `kernels` | 一个或多个 CachyOS 内核 |
| `boot_entry` | `last`（计算机继续启动当前所启动的系统）、`first`、`none` |
| `firewall` | `ufw`, `firewalld`, `none` |
| `firewall_incoming` | `deny`（没有任何规则涉及的连接会被拒绝）、`allow` |

[`docs/zh_CN/settings.md`](../docs/zh_CN/settings.md) 通过示例说明了每一项设置，包括防火墙规则、软件包、SSH 主机密钥、需要保留的家目录，以及如何在多个设置文件之间共用设置。

## 测试

运行单元测试：

```sh
podman build --target test .
```

完整安装会在一张磁盘映像上试运行，随后由虚拟机启动该映像：

```sh
sudo tests/vm/make-test-disk <DIR> <INSTALLER>
sudo <INSTALLER> --yes <DIR>/test.toml
sudo tests/vm/boot-test-disk <DIR> <OVMF_CODE> <OVMF_VARS>
```

| 命令 | 说明 |
|-|-|
| `make-test-disk <DIR> <INSTALLER> <SETTING>=<VALUE>...` | 尝试其他设置 |
| `test-questions <DIR> <INSTALLER>` | 演练安装过程中的各项询问 |
| `test-live <DIR> <ISO> <OVMF_CODE> <OVMF_VARS>` | 从 Live 系统的 ISO 运行安装 |

它们需要 `qemu-system-x86_64`、OVMF 的固件文件和 `podman`。

## 兼容性

已在以下环境中测试：

- Ubuntu 24.04，已安装系统
- Linux Mint 27（Cinnamon），Live 系统
- CachyOS 261123，Live 系统

每种测试环境都会将系统安装到一张磁盘映像上，再由 QEMU 使用 OVMF 启动该映像。在 Ubuntu 环境下，所有引导加载器和文件系统都安装并启动过，其中包括 LUKS 和 ZFS 加密。

## 致谢

- [New-Cli-Installer](https://github.com/CachyOS/New-Cli-Installer)，CachyOS 的命令行安装程序，本程序基于它构建
- [fmt](https://github.com/fmtlib/fmt)、[spdlog](https://github.com/gabime/spdlog)、[toml++](https://github.com/marzer/tomlplusplus)、[yaml-cpp](https://github.com/jbeder/yaml-cpp)、[RapidJSON](https://github.com/Tencent/rapidjson)、[CTRE](https://github.com/hanickadot/compile-time-regular-expressions) 和 [cpr](https://github.com/libcpr/cpr)

## 免责声明

This project is not affiliated with, endorsed by, or sponsored by CachyOS or its maintainers. "CachyOS" refers to the software developed by the CachyOS team (https://cachyos.org) and is referenced here solely for descriptive purposes.

## 许可证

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
| [New-Cli-Installer](https://github.com/CachyOS/New-Cli-Installer) | Forked from | [GPL-3.0-only](../LICENSES/New-Cli-Installer-GPL-3.0-only.txt) | Copyright (C) 2022-2024 Vladislav Nepogodin | Yes |
| [CPM.cmake](https://github.com/cpm-cmake/CPM.cmake) | Copied into `cmake/CPM.cmake` | [MIT](../LICENSES/CPM.cmake-MIT.txt) | Copyright (c) 2019-2022 Lars Melchior and contributors | No |

All other code in this repository, including changes made to the code 
above, is licensed under the GNU General Public License, Version 3. The commit history of 
this repository, together with snippets and file headers marked in the 
source files, identifies which code belongs to which project. Files that 
contain code from more than one project are subject to all applicable 
licenses. Contributions to this repository are accepted only under the 
GNU General Public License, Version 3 ("inbound = outbound" principle).
