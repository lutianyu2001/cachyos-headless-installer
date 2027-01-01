# 设置

<p align="right">
    <a href="../settings.md">English</a> | <strong>中文</strong>
</p>

本文介绍如何编写 `cachyos-headless-installer` 所读取的设置文件。程序的运行方法见 [README](../../README/README_CN.md)。

设置文件的格式是 TOML。你可以从 [`examples/settings.toml`](../../examples/settings.toml) 复制一份作为起点，其中列出了每项设置以及省略时使用的值；也可以从 [`examples/reuse-existing-system.toml`](../../examples/reuse-existing-system.toml) 复制一份填写完整的文件。下面的内容就足以完成一次安装：

```toml
root = "PARTUUID=<PARTUUID>"
esp = "PARTUUID=<PARTUUID>"
host_name = "<HOST_NAME>"
user_name = "<USER_NAME>"
```

这四项中缺少的内容会在安装开始时询问，密码也是如此。

## 目录

- [分区](#分区)
- [用户](#用户)
- [语言、键盘与时间](#语言键盘与时间)
- [内核与桌面](#内核与桌面)
- [引导加载程序](#引导加载程序)
- [文件系统与加密](#文件系统与加密)
- [防火墙](#防火墙)
- [软件包](#软件包)
- [网络连接](#网络连接)
- [SSH](#ssh)
- [内核参数与其他文件系统](#内核参数与其他文件系统)
- [系统日志](#系统日志)
- [内核崩溃日志](#内核崩溃日志)
- [脚本](#脚本)
- [多个设置文件](#多个设置文件)

## 分区

列出各个分区及其 `PARTUUID`：

```sh
lsblk -o NAME,SIZE,FSTYPE,LABEL,PARTUUID
```

| 设置项 | 值 |
|-|-|
| `root` | 要安装到的分区；**该分区会被格式化** |
| `esp` | EFI 系统分区；其中只会放入 CachyOS 的引导加载程序和恢复镜像 |

两者必须位于同一块磁盘上。也可以直接写 `/dev/nvme0n1p5` 这样的设备。

### 更多分区

也可以格式化其他分区，用于新系统的某个目录或作为 swap。这些分区必须已经存在，并且可以位于另一块磁盘上。**其中的所有内容都会丢失。**

```toml
[[partitions_to_format]]
partition = "PARTUUID=<PARTUUID>"
file_system = "ext4"
mount = "/home"

[[partitions_to_format]]
partition = "PARTUUID=<PARTUUID>"
file_system = "swap"
```

它们写在所有其他设置之后，和[脚本](#脚本)放在一起。

| 键 | 值 |
|-|-|
| `partition` | 分区，写法与 `root` 相同 |
| `file_system` | `btrfs`、`xfs`、`ext4`、`f2fs`、`swap` 或 `encrypted-swap` |
| `mount` | 该分区要挂载到的目录，swap 不写。不能是 `/boot`、`/etc`、`/usr` 或系统启动所依赖的其他目录 |
| `label` | 文件系统的标签，`encrypted-swap` 不写 |
| `mount_options` | 挂载时使用的选项，以逗号分隔 |

计算机无法休眠到 `encrypted-swap`。`encrypt_root` 不会加密这些分区中的任何一个。对于需要保留文件的分区，应改为写入 [`fstab`](#内核参数与其他文件系统)。

## 用户

```toml
user_name = "alice"
full_name = "Alice"
password_hash = "<HASH>"
user_shell = "/usr/bin/zsh"
```

运行 `openssl passwd -6` 时，程序会要求输入密码，并输出对应的 `<HASH>`。

| 设置项 | 取值 | 省略时 |
|-|-|-|
| `full_name` | 登录界面上显示的名称 | 无 |
| `password_hash` | 用户密码的哈希值 | 会要求输入 |
| `root_password_hash` | root 密码的哈希值 | 与用户密码相同 |
| `user_without_password` | `true`：用户没有密码，系统也不会要求输入密码，`sudo` 也不例外 | `false` |
| `autologin` | `true`：无需密码即可登录到第一个桌面，第一个桌面为 `cosmic` 或 `none` 时不可用 | `false` |
| `user_shell` | `/bin/bash`、`/usr/bin/zsh` 或 `/usr/bin/fish` | `/bin/bash` |
| `user_groups` | 用户所属的用户组。其中不包含 `wheel` 时，就无法使用 `sudo` | `wheel`、`rfkill`、`sys`、`users`、`lp`、`video`、`network`、`storage`、`audio` |

## 语言、键盘与时间

示例配置将语言设为中文，日期和数字采用美国写法，键盘使用不带死键的德语布局：

```toml
locale = "zh_CN.UTF-8"
numbers_dates_locale = "en_US.UTF-8"
keymap = "de"
keymap_variant = "nodeadkeys"
timezone = "America/New_York"
```

| 设置项 | 省略时 |
|-|-|
| `locale` | `en_US.UTF-8` |
| `numbers_dates_locale` | 与 `locale` 相同 |
| `keymap` | `us` |
| `keymap_variant` | 布局保持原样 |
| `second_keymap`、`second_keymap_variant` | 没有第二布局 |
| `keymap_switch` | `alt_shift_toggle` |
| `keyboard_model` | 未设置 |
| `timezone` | `UTC` |
| `hardware_clock` | `utc` |

配置两个布局，用 Caps Lock 切换：

```toml
keymap = "us"
second_keymap = "ru"
keymap_switch = "caps_toggle"
```

会话启动时使用第一个布局。如果唯一配置的布局不含拉丁字母，系统会在它前面加上 `us`。

以下命令会分别列出布局、变体、模型和切换方式的名称；配置时，切换方式的名称不带 `grp:` 前缀：

```sh
localectl list-x11-keymap-layouts
localectl list-x11-keymap-variants <LAYOUT>
localectl list-x11-keymap-models
localectl list-x11-keymap-options | grep '^grp:'
```

如果这台电脑还会启动 Windows，请设置 `hardware_clock = "local"`，否则两个系统会互相改动对方的时间。

## 内核与桌面

```toml
kernels = ["linux-cachyos", "linux-cachyos-lts"]
desktop = "kde"
```

- `kernels`：CachyOS 的一个或多个内核。默认启动第一个；rEFInd 则启动最新的一个。
- `desktop`：`kde`、`xfce`、`gnome`、`cinnamon`、`mate`、`lxqt`、`lxde`、`cosmic`、`hyprland`、`niri`、`mangowm`、`wayfire`、`i3wm`、`qtile`、`bspwm` 或 `openbox`。`none` 表示使用文本登录。

如需在登录界面切换多个桌面，请将它们全部列出，第一个为默认桌面。支持以下组合：

- `["kde", "xfce"]`
- `["xfce", "kde"]`
- `["gnome", "xfce"]`
- `["niri", "kde"]`
- `["kde", "niri", "lxde"]`
- `["cosmic", "kde"]`
- `["kde", "cosmic"]`

CachyOS 的自有外观会随第一个具备该外观的桌面一同提供；其余桌面则可能保持各自项目发布时的原样。

### 密钥环

```toml
keyring = "gnome-keyring"
```

程序保存密码的位置。如果不设置，密码会存入桌面环境自带的密钥环，对 KDE 来说就是 KWallet。

| `keyring` | |
|-|-|
| `gnome-keyring` | GNOME 密钥环；仅在桌面包含 `kde` 时可用 |
| `oo7` | oo7，面向同一批程序的较新的密钥环；仅当 `kde` 是唯一的桌面时可用 |

选用其中任意一种时，KDE 自身程序的密码也会存入其中；保留下来的家目录则会继续沿用另一个桌面存入 GNOME 密钥环中的密码。`oo7` 会在第一次使用时把这些密码复制到自己专用的文件里，此后再由它保存的密码，仍然使用 GNOME 密钥环的系统就看不到了。使用密码登录时会打开密钥环；使用 `autologin` 时，密钥环会在某个程序首次需要它时索要自己的密码。

## 引导加载程序

```toml
boot_loader = "grub"
boot_entry = "last"
```

| `boot_loader` | |
|-|-|
| `grub` | 将内核存放于根分区中 |
| `systemd-boot`、`limine` | 将内核存放于 EFI 系统分区中，该分区需为内核预留空间 |
| `refind` | 内核同样存放于 EFI 系统分区中，并且只能通过启动项或其他启动菜单启动 |

| `boot_entry` | |
|-|-|
| `last` | 计算机继续启动目前启动的系统 |
| `first` | 计算机启动 CachyOS |
| `none` | 固件中不添加启动项，CachyOS 由其他系统的启动菜单启动 |

`list_other_systems = true` 会在 GRUB 菜单中列出本机的其他系统：Windows 和各个 Linux。根分区已加密或位于 btrfs 子卷中的 Linux 由它自己的引导加载程序启动，因此选中后会先显示它自己的菜单；它的引导加载程序必须在 `esp` 指定的 EFI 系统分区中，否则不会列出。

使用桌面环境时，启动菜单还会提供 CachyOS 的恢复镜像，用于恢复 btrfs 快照。它会在 EFI 系统分区中占用约 80 MiB 空间；设置 `excluded_packages = ["cachyos-recovery"]` 可将其排除。该软件包后续的更新会为该镜像添加一个启动项，排在启动顺序的最后。

## 文件系统与加密

```toml
root_file_system = "btrfs"
encrypt_root = true
```

- `root_file_system`：可选值为 `btrfs`、`xfs`、`ext4`、`f2fs` 或 `zfs`。引导菜单可以启动 `btrfs` 快照，但 systemd-boot 的引导菜单除外。使用 `zfs` 时，运行安装程序的环境需要提供其内核模块。
- `encrypt_root`：每次启动计算机时都需要输入口令。同时使用 `zfs` 和 `grub` 时不能加密。
- `encryption_passphrase`：省略该选项时，会要求输入口令。使用 `zfs` 时，口令至少需要 8 个字符。
- `root_uuid`：新文件系统的 UUID。省略时，分区会沿用原有的 UUID，其他系统中引用了该 UUID 的引导菜单仍能正常工作。使用 `zfs` 时不可用。
- `root_mount_options`：根文件系统的挂载选项。使用 `zfs` 时不可用。

使用与 CachyOS 默认不同的 btrfs 子卷：

```toml
root_mount_options = "noatime,compress=zstd:3"
btrfs_subvolumes = [
  { name = "@", mount = "/" },
  { name = "@home", mount = "/home" },
  { name = "@log", mount = "/var/log" },
]
```

`/` 对应的子卷始终是 `@`。它的快照不会包含其他子卷中的内容。

## 防火墙

| 设置项 | 值 | 省略时 |
|-|-|-|
| `firewall` | `ufw`、`firewalld` 或 `none` | `ufw` |
| `firewall_incoming` | 未被任何规则匹配的连接如何处理：`deny` 或 `allow` | `deny` |
| `firewall_allow` | 允许入站的规则 | 无 |
| `firewall_deny` | 拒绝入站的规则 | 无 |

使用 `deny` 时，[SSH 服务器](#ssh)的端口仍会放行；桌面为 `kde` 时，KDE Connect 也会放行。即使不启用 SSH 服务器，firewalld 也会放行 22 端口。

除一个端口外，允许所有入站连接：

```toml
firewall = "firewalld"
firewall_incoming = "allow"
firewall_deny = ["445/tcp"]
```

除若干端口外，拒绝所有入站连接：

```toml
firewall_allow = ["22/tcp", "8000-8100/udp"]
```

### 规则

除端口外还有其他内容的规则，要用花括号括起来，并写在一行里。

指定名称和描述，防火墙会显示这两项：

```toml
firewall_allow = [
  { name = "web", description = "The test server", ports = ["80/tcp", "3000-3999/tcp"] },
]
```

只允许来自部分地址：

```toml
firewall_allow = [
  { ports = "5432/tcp", from = ["192.168.0.0/24", "fd00::/64"] },
]
```

只允许发往本机的某个地址：

```toml
firewall_allow = [
  { ports = "6000/tcp", to = "192.168.0.5" },
]
```

允许来自某个地址的所有连接：

```toml
firewall_allow = [
  { from = "192.168.0.7" },
]
```

只指定协议，不指定端口：

```toml
firewall_allow = [
  { protocols = ["esp", "ah"] },
]
```

使用 ufw 限制新建连接数：

```toml
firewall_allow = [
  { ports = "22/tcp", limit = true },
]
```

使用 firewalld 时的写法：

```toml
firewall_allow = [
  { ports = "22/tcp", limit = "10/m" },
]
```

立即回绝，不让对方计算机一直等待响应：

```toml
firewall_deny = [
  { ports = "445/tcp", reject = true },
]
```

| 键 | 值 |
|-|-|
| `ports` | `<PORT>/<PROTOCOL>` 或 `<FIRST>-<LAST>/<PROTOCOL>`。协议为 `tcp` 或 `udp`，使用 firewalld 时还可以是 `sctp` 或 `dccp` |
| `protocols` | 使用 ufw 时为 `ah`、`esp`、`gre`、`vrrp`，IPv4 下还有 `igmp` 和 `ipv6`；使用 firewalld 时可为 `/etc/protocols` 中的任意协议 |
| `from`, `to` | IPv4 或 IPv6 的地址或网段 |
| `limit` | 只能在 `firewall_allow` 中使用。使用 ufw 时取 `true`，同一地址每 30 秒最多可建立 5 个连接。使用 firewalld 时取 `<NUMBER>/<UNIT>`，按所有地址合计，单位可以是 `s`、`m`、`h` 或 `d`；最多允许 5 个连接同时到达 |
| `reject` | 只能在 `firewall_deny` 中使用，取值为 `true` |
| `name` | 最长 64 个字符，只能包含字母、数字、`-` 和 `_`，且首字符必须是字母。不能使用防火墙已知的服务名，例如 `ssh` 或 `http` |
| `description` | 只能写一行；需要指定 `name` |

`ports`、`protocols`、`from` 和 `to` 可以取单个值，也可以取列表。既没有 `ports` 也没有 `protocols` 的规则适用于全部流量，使用 firewalld 时不能带 `name`。

### 哪条规则生效

当多条规则都涉及同一个连接时：

1. 优先选择 `from` 范围更窄的规则；
2. 其次选择 `to` 范围更窄的规则；
3. 最后选择拒绝该连接的规则。

因此，一个端口可以对某个网络开放，但对该网络中的某台计算机关闭：

```toml
firewall_allow = [{ ports = "5432/tcp", from = "192.168.0.0/24" }]
firewall_deny = [{ ports = "5432/tcp", from = "192.168.0.66" }]
```

## 软件包

```toml
additional_package_groups = ["Printing-Support"]
additional_packages = ["neovim", "podman"]
excluded_packages = ["cachyos-fish-config"]
```

- `additional_package_groups`：图形化安装程序的 “Additional packages” 页面上默认未勾选的分组，例如 `Printing-Support`、`Support for HP Printer/Scanner` 或 `Accessibility Tools`。
- `additional_packages`：来自 CachyOS 软件仓库的额外软件包。
- `excluded_packages`：原本会被安装、但被排除在外的软件包。
- `install_drivers`：设为 `false` 时不添加适用于本机硬件的驱动，例如 NVIDIA 的驱动。
- `update_reminders`：设为 `false` 时不安装提醒更新的 `cachy-update`。
- `package_lists`：用于代替 CachyOS 的 [`net-profiles.toml`](https://github.com/CachyOS/New-Cli-Installer/blob/master/net-profiles.toml) 的软件包和服务列表，格式与之相同，可以是一个地址，也可以是一个相对于设置文件所在位置的文件。

`ufw` 和 `firewalld` 不能写入 `additional_packages` 和 `excluded_packages`，使用哪一个由 `firewall` 决定。

## 网络连接

将运行安装程序的系统上 NetworkManager 保存的网络连接一并带上，包括无线网络的密码：

```toml
copy_network_connections = true
```

## SSH

### 端口

为每个端口各启动一个 SSH 服务器，开机时运行，并在防火墙中放行这些端口：

```toml
ssh_ports = [22, 2222]
```

它们是各自独立的服务：第一个端口是 `sshd.service`，第二个是 `sshd-port-2222.service`。停止或重启其中一个，不影响另一个。所有服务都读取 `/etc/ssh/sshd_config`。

让一个服务器使用多个端口时，在列表中再写一个列表：

```toml
ssh_ports = [[22, 2222], 120]
```

如果你自己的[规则](#规则)已经涉及某个端口，这个端口就只按那条规则处理，例如只允许从一个网络接入：

```toml
ssh_ports = 22
firewall_allow = [{ ports = "22/tcp", from = "192.168.0.0/24" }]
```

省略 `ssh_ports` 时，只有设置了 `ssh_authorized_keys` 才会启动服务器，使用 22 端口。

### 公钥

使用密钥通过 SSH 登录：

```toml
ssh_authorized_keys = "<PUBLIC_KEY_FILE>"
```

该值可以是一个文件，也可以是密钥本身（`ssh-ed25519 ...`）；有多个时每行写一个，放在 `"""` 之间。

### 主机密钥

保留这台计算机当前的密钥，让其他计算机仍能识别它。把私钥写入一个文件：

```sh
sudo sh -c 'umask 077; cat /etc/ssh/ssh_host_*_key > <KEY_FILE>'
```

```toml
ssh_host_keys = "<KEY_FILE>"
```

相对路径以设置文件所在的位置为起点计算。如果有多个文件，就把这些文件写在 `"""` 之间，每行写一个。如果省略这一项，系统会使用新的密钥。

## 内核参数与其他文件系统

```toml
kernel_parameters = "pci=realloc"
fstab = """
UUID=<UUID> /home btrfs subvol=/@home,defaults,noatime 0 0
"""
```

- `kernel_parameters`：这些参数会添加到内核命令行中。
- `fstab`：这些行会添加到 `/etc/fstab`，用于挂载数据盘或需要保留的家目录。保留的家目录中，文件必须属于 ID 为 1000 的用户。

## 系统日志

```toml
system_log_max_size = "8G"
```

系统日志（可通过 `journalctl` 查看）最多可以占用多少磁盘空间，超出后会删除最早的记录。`M` 表示 MiB，`G` 表示 GiB。省略此设置时，采用 CachyOS 设定的 50 MiB。

## 内核崩溃日志

```toml
save_kernel_crash_logs = true
```

内核崩溃时，其最后的消息会保留在主板的固件中，即使故障出在磁盘上也是如此。
下一次启动时，这些消息会被移到 `/var/lib/systemd/pstore`：

```sh
sudo find /var/lib/systemd/pstore -name dmesg.txt
```

如果计算机在内核来得及响应之前就完全卡死，则不会留下日志。省略此设置时，不保留任何日志。

## 脚本

```toml
[[scripts]]
when = "download"
run = "fetch-theme.sh"

[[scripts]]
when = "end"
run = "set-up-theme.sh"
```

安装程序会按书写顺序运行你自定义的程序。在 TOML 中，写在某个 `[[scripts]]` 下面的所有内容都属于该脚本，因此脚本应放在文件末尾、所有其他设置之后。

- `run`：要运行的文件，其路径相对于设置文件所在位置解析。文件首行指明由哪个程序执行，例如 `#!/bin/sh`。
- `when`：运行时机，始终以 root 身份执行：

| `when` | 运行位置 | 运行时机 |
| --- | --- | --- |
| `download` | 在启动安装程序的系统上，脚本所在目录中 | 在其他所有内容下载完成后、任何内容被格式化之前 |
| `packages` | 在新系统中 | 新系统的软件包和用户就位后、创建初始 ramdisk 和引导加载程序之前 |
| `end` | 在新系统中 | 在其他一切完成后 |

只有 `download` 阶段能访问互联网，其他脚本需要的内容会在该阶段下载到 `$SCRIPT_FILES` 目录中，所有脚本都能访问该目录。`$SCRIPT_WHEN` 保存脚本的 `when` 值，因此一个文件可以用于多个阶段。新系统中没有服务在运行，`systemctl enable` 可用，`systemctl start` 则不起作用。

脚本执行失败会终止安装。如果失败的是 `download` 阶段的脚本，此时尚未做任何更改；如果失败的是其他阶段的脚本，新系统尚未装好，可以重新运行安装程序。每次联网运行安装程序时，都会再次运行 `download` 阶段的脚本，即使它们要下载的文件已经在目录里。

[`recovery-network.sh`](../../examples/recovery-network.sh) 是一个示例，CachyOS 的恢复镜像不带网卡驱动，这个脚本让它能够联网。插上网线就能用；要用 Wi-Fi，在恢复镜像中按 Ctrl+Alt+F2 打开 `iwctl`。要输入的命令和支持的网卡，见脚本开头。

## 多个设置文件

设置文件中没有写的设置，会从 `extends` 列出的文件中取得：

```toml
extends = ["laptop.toml", "common.toml"]
host_name = "cachy"
```

如果这两个文件都设置了同一项，以 `laptop.toml` 为准。`firewall_allow` 这样的列表会被整体替换，不会追加到原有列表中。相对路径从写有 `extends` 的文件所在位置开始解析。
