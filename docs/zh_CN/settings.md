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
- [SSH 主机密钥](#ssh-主机密钥)
- [内核参数与其他文件系统](#内核参数与其他文件系统)
- [系统日志](#系统日志)
- [内核崩溃日志](#内核崩溃日志)
- [多个设置文件](#多个设置文件)

## 分区

列出分区及其 `PARTUUID`：

```sh
lsblk -o NAME,SIZE,FSTYPE,LABEL,PARTUUID
```

| 设置项 | 值 |
|-|-|
| `root` | 用于安装的分区；**该分区会被格式化** |
| `esp` | EFI 系统分区；其中只会放入 CachyOS 的引导加载程序和恢复镜像 |

`root` 和 `esp` 必须位于同一块磁盘上。也可以直接写 `/dev/nvme0n1p5` 这样的设备。

## 用户

```toml
user_name = "alice"
full_name = "Alice"
password_hash = "<HASH>"
user_shell = "/usr/bin/zsh"
```

运行 `openssl passwd -6` 后，它会提示输入密码，然后打印出对应的 `<HASH>`。

| 设置项 | 值 | 省略时 |
|-|-|-|
| `full_name` | 登录界面显示的名字 | 无 |
| `password_hash` | 用户密码的哈希值 | 提示输入 |
| `root_password_hash` | root 密码的哈希值 | 与用户密码相同 |
| `autologin` | `true` 表示无需密码即可登录第一个桌面；第一个桌面为 `cosmic` 或 `none` 时不可用 | `false` |
| `user_shell` | `/bin/bash`、`/usr/bin/zsh` 或 `/usr/bin/fish` | `/bin/bash` |

## 语言、键盘与时间

下面这个示例使用中文，日期和数字采用美国格式，键盘使用不带死键的德语布局：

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
| `keymap_variant` | 按照布局原本的设置 |
| `timezone` | `UTC` |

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

## 引导加载程序

```toml
boot_loader = "grub"
boot_entry = "last"
```

| `boot_loader` | |
|-|-|
| `grub` | 将内核保存在根分区中 |
| `systemd-boot`、`limine` | 将内核保存在 EFI 系统分区中，该分区需要为内核预留空间 |
| `refind` | 与上一项相同，且只能通过启动项或其他启动菜单启动 |

| `boot_entry` | |
|-|-|
| `last` | 计算机继续启动它当前启动的系统 |
| `first` | 计算机启动 CachyOS |
| `none` | 不会向固件添加启动项，CachyOS 由其他系统的启动菜单启动 |

如果使用桌面环境，启动菜单中还会提供 CachyOS 的恢复镜像，用于恢复 btrfs 快照。它会在 EFI 系统分区中占用约 80 MiB 空间。设置 `excluded_packages = ["cachyos-recovery"]` 可将其排除。该软件包日后更新时，会为恢复镜像添加一个启动项，排在启动顺序的末尾。

## 文件系统与加密

```toml
root_file_system = "btrfs"
encrypt_root = true
```

- `root_file_system`：可设为 `btrfs`、`xfs`、`ext4`、`f2fs` 或 `zfs`。启动菜单可以启动 `btrfs` 快照，但 systemd-boot 的启动菜单除外。使用 `zfs` 时，运行安装程序的环境需要提供其内核模块。
- `encrypt_root`：每次启动计算机时都需要输入口令。同时使用 `zfs` 和 `grub` 时不能加密。
- `encryption_passphrase`：省略时会提示输入。使用 `zfs` 时，口令至少需要 8 个字符。
- `root_uuid`：新文件系统的 UUID。省略时，分区会保留现有的 UUID，其他系统中指定该 UUID 的启动菜单仍可继续工作。使用 `zfs` 时不可用。

## 防火墙

| 设置项 | 值 | 省略时 |
|-|-|-|
| `firewall` | `ufw`、`firewalld` 或 `none` | `ufw` |
| `firewall_incoming` | 未被任何规则匹配的连接如何处理：`deny` 或 `allow` | `deny` |
| `firewall_allow` | 允许入站的规则 | 无 |
| `firewall_deny` | 拒绝入站的规则 | 无 |

使用 `deny` 时，firewalld 仍会允许 SSH 入站，ufw 则不会。桌面为 `kde` 时，KDE Connect 会被放行。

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

- `additional_package_groups`：图形安装程序的“Additional packages”页面中默认未勾选的包组，例如 `Printing-Support`、`Support for HP Printer/Scanner` 或 `Accessibility Tools`。
- `additional_packages`：来自 CachyOS 软件仓库的更多软件包。
- `excluded_packages`：原本会被安装但会被排除的软件包。

`ufw` 和 `firewalld` 不能写入这两个列表，使用哪一个由 `firewall` 决定。

## SSH 主机密钥

保留这台计算机当前的密钥，以便其他计算机继续识别它。将私钥放入一个文件：

```sh
sudo sh -c 'umask 077; cat /etc/ssh/ssh_host_*_key > <KEY_FILE>'
```

```toml
ssh_host_keys = "<KEY_FILE>"
```

相对路径从设置文件所在位置开始解析。如果有多个文件，则每个文件占一行，放在 `"""` 之间。省略时，系统会获得新密钥。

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

[`recovery-network.sh`](../../examples/recovery-network.sh) 是一个示例，CachyOS 的恢复镜像不带网卡驱动，这个脚本让它能用网线联网。

## 多个设置文件

设置文件中没有写的设置，会从 `extends` 列出的文件中取得：

```toml
extends = ["laptop.toml", "common.toml"]
host_name = "cachy"
```

如果这两个文件都设置了同一项，以 `laptop.toml` 为准。`firewall_allow` 这样的列表会被整体替换，不会追加到原有列表中。相对路径从写有 `extends` 的文件所在位置开始解析。
