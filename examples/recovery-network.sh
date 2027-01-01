#!/bin/sh
# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-or-later

# An example of `[[scripts]]`: gives CachyOS's recovery image the network, which it comes without. It adds the drivers
# of the common wired cards and of Intel's and some of MediaTek's Wi-Fi cards, and asks for an address on every one of
# them (DHCP). A cable needs nothing more. For Wi-Fi, press "Ctrl+Alt+F2" in the recovery image, where iwctl runs, and
# type:
#
#   station wlan0 scan
#   station wlan0 get-networks
#   station wlan0 connect <NETWORK>
#
# The password is asked for and not saved. "Ctrl+Alt+F1" leads back to the menu. In the settings:
#
#   [[scripts]]
#   when = "download"
#   run = "recovery-network.sh"
#
#   [[scripts]]
#   when = "end"
#   run = "recovery-network.sh"
#
# The drivers have to be those of the very kernel in the image, so they come from Arch Linux's archive of packages:
# about 160 MB to download. What Wi-Fi needs besides, the cards' firmware and iwd, is taken from the installed system.
# About 25 MB go into the EFI system partition. When pacman updates the image, a hook of pacman downloads the drivers
# for the new one. In the installed system, as root:
#
#   /usr/local/lib/recovery-network update     does that by hand
#   /usr/local/lib/recovery-network remove     takes away all that this script added

set -eu

drivers='r8169 realtek e1000e igb igc atlantic alx tg3 mlx5_core r8152 ax88179_178a cdc_ether cdc_ncm'
# iwlwifi with its two parts: Intel's AC 7260 and later, AX200, AX210, BE200, and Killer's cards made of them;
# mt7921e: MediaTek's MT7921 and MT7922, also sold as AMD's RZ608 and RZ616
wifi_drivers='iwlwifi iwlmvm iwlmld mt7921e'

archive=https://archive.archlinux.org/packages/l/linux-lts
image=/usr/lib/cachyos-recovery/cachyos-recovery.efi
self=/usr/local/lib/recovery-network
hook=/etc/pacman.d/hooks/96-recovery-network.hook
addon=EFI/Linux/cachyos-recovery.efi.extra.d/network.addon.efi

error() {
    printf '==> ERROR: %s\n' "$1" >&2
    exit 1
}

# the version of the kernel in the image read from the standard input, such as 6.18.70-1-lts
kernel_version() {
    LC_ALL=C grep -aoE '[0-9]+\.[0-9]+\.[0-9]+-[0-9]+-lts' | sort | uniq -c | sort -rn | awk 'NR == 1 {print $2}'
}

# downloads the package of kernel $1 and its signature into the directory $2, as linux-lts.pkg and linux-lts.pkg.sig
fetch() {
    release=${1%-lts}
    [ "$(cat "$2/linux-lts.version" 2> /dev/null)" != "$release" ] || return 0
    printf '  -> Downloading the drivers of Linux %s\n' "$release"
    # the package of 6.18.0-1 is named 6.18-1
    for name in "$release" "$(printf '%s\n' "$release" | sed 's/\.0-/-/')"; do
        url=$archive/linux-lts-$name-x86_64.pkg.tar.zst
        if curl -fsSL --retry 3 -o "$2/linux-lts.pkg.sig" "$url.sig" \
            && curl -fsSL --retry 3 -o "$2/linux-lts.pkg" "$url"; then
            printf '%s\n' "$release" > "$2/linux-lts.version"
            return 0
        fi
    done
    error "could not download the drivers of Linux $release from $archive"
}

# prints where the EFI system partition is that holds the image
find_esp() {
    for directory in /boot/efi /efi /boot; do
        if [ -e "$directory/EFI/Linux/cachyos-recovery.efi" ]; then
            printf '%s\n' "$directory"
            return 0
        fi
    done
    return 1
}

# copies the file $1 of the installed system's firmware, compressed or not, into the add-on
copy_firmware() {
    for file in "/usr/lib/firmware/$1" "/usr/lib/firmware/$1.zst" "/usr/lib/firmware/$1.xz"; do
        if [ -e "$file" ]; then
            target=$added$file
            mkdir -p "${target%/*}"
            cp -L "$file" "$target"
        fi
    done
}

# Prints the firmware files that iwlwifi would take, from the names of its newest ones on the standard input. It tries
# one version after the other downwards: c99, c98, ..., 101, 100, ... Of the files that are there, one for each card.
# Those of a card that is not named may be as new as the newest name. The cards before the AC 7260 have another driver.
intel_firmware() {
    {
        sed 's/^/name /'
        find /usr/lib/firmware/ -maxdepth 1 -name 'iwlwifi-*.ucode*' | sed 's/.*\//file /; s/\.zst$//; s/\.xz$//'
    } | awk '
        {
            card = $2; sub(/-[^-]*$/, "", card)
            version = $2; sub(/.*-/, "", version); sub(/\.ucode$/, "", version)
            if ($2 !~ /\.ucode$/ || card ~ /^iwlwifi-[1-6]/ && card !~ /^iwlwifi-316/) next
            number = version ~ /^c/ ? 1000 + substr(version, 2) : version + 0
        }
        $1 == "name" {newest[card] = number; if (number > any) any = number}
        $1 == "file" && number <= (card in newest ? newest[card] : any) && number > best[card] {
            best[card] = number; file[card] = $2
        }
        END {for (card in file) {print file[card]; print card ".pnvm"}}'
}

# adds what Wi-Fi needs besides the drivers: the firmware of the cards, and iwd with its libraries, since the image may
# have older ones
add_wifi() {
    modinfo -b "$kernel" -k "$1" -F firmware iwlwifi | intel_firmware > "$work/firmware"
    printf 'regulatory.db\nregulatory.db.p7s\n' >> "$work/firmware"
    while read -r file; do
        copy_firmware "$file"
    done < "$work/firmware"

    programs=/usr/lib/recovery-network
    run="$programs/ld-linux-x86-64.so.2 --library-path $programs $programs"
    mkdir -p "$added$programs" "$added/usr/share/dbus-1/system.d"
    cp /usr/lib/iwd/iwd /usr/bin/iwctl "$added$programs/"
    ldd /usr/lib/iwd/iwd /usr/bin/iwctl \
        | awk '$3 ~ /^\// {print $3} $1 ~ /^\/.*\/ld-/ {print $1}' | sort -u > "$work/libraries"
    while read -r library; do
        cp -L "$library" "$added$programs/"
    done < "$work/libraries"
    cp /usr/share/dbus-1/system.d/iwd-dbus.conf "$added/usr/share/dbus-1/system.d/"
    # the keyboard as the installed system has it, for the password
    [ ! -e /etc/vconsole.conf ] || cp /etc/vconsole.conf "$added/etc/"

    # the card keeps the kernel's name, wlan0
    printf '[Match]\nType=wlan\n\n[Link]\nNamePolicy=keep kernel\n' > "$added/etc/systemd/network/25-wifi.link"
    printf '[Match]\nType=wlan\n\n[Network]\nDHCP=yes\n\n[DHCPv4]\nRouteMetric=600\n' \
        > "$added/etc/systemd/network/25-wifi.network"
    cat > "$added/etc/systemd/system/recovery-iwd.service" << END
[Unit]
Description=Wi-Fi
DefaultDependencies=no
Requires=dbus.socket
After=dbus.socket

[Service]
Type=dbus
BusName=net.connman.iwd
ExecStartPre=-/usr/bin/rfkill unblock wlan
ExecStart=$run/iwd
StateDirectory=iwd
Restart=on-failure
END
    cat > "$added/etc/systemd/system/recovery-iwctl.service" << END
[Unit]
Description=iwctl on the second console
DefaultDependencies=no
Wants=recovery-iwd.service
After=recovery-iwd.service systemd-vconsole-setup.service

[Service]
ExecStartPre=/usr/bin/echo station wlan0 scan
ExecStartPre=/usr/bin/echo station wlan0 get-networks
ExecStartPre=/usr/bin/echo station wlan0 connect <NETWORK>
ExecStart=$run/iwctl
Environment=TERM=linux
StandardInput=tty-force
StandardOutput=tty
TTYPath=/dev/tty2
TTYReset=yes
Restart=always
RestartSec=1
END
    ln -s ../recovery-iwctl.service "$units/"
}

# makes the add-on of the image for kernel $1 from the package in the directory $2
build() {
    pacman-key --verify "$2/linux-lts.pkg.sig" "$2/linux-lts.pkg" > /dev/null 2>&1 \
        || error 'the signature of the package with the drivers is not right'
    kernel=$work/kernel
    added=$work/added
    mkdir -p "$kernel" "$added/usr/lib/modules/$1"
    bsdtar -xf "$2/linux-lts.pkg" -C "$kernel" "usr/lib/modules/$1"
    ln -s usr/lib "$kernel/lib"
    depmod -b "$kernel" "$1"
    wifi=
    if [ -x /usr/lib/iwd/iwd ]; then
        wifi=yes
        drivers="$drivers $wifi_drivers"
    fi
    for driver in $drivers; do
        modprobe -d "$kernel" -S "$1" --show-depends "$driver" > "$work/files"
        awk '$1 == "insmod" {sub(/.*\/lib\/modules\//, "", $2); print $2}' "$work/files"
    done | sort -u > "$work/modules"
    while read -r module; do
        mkdir -p "$added/usr/lib/modules/${module%/*}"
        cp "$kernel/usr/lib/modules/$module" "$added/usr/lib/modules/$module"
    done < "$work/modules"
    cp "$kernel/usr/lib/modules/$1"/modules.* "$added/usr/lib/modules/$1/"
    for driver in $drivers; do
        [ "$driver" = iwlwifi ] || modinfo -b "$kernel" -k "$1" -F firmware "$driver"
    done | sort -u > "$work/firmware"
    while read -r file; do
        copy_firmware "$file"
    done < "$work/firmware"

    units=$added/etc/systemd/system/cachyos-recovery.target.wants
    mkdir -p "$added/etc/systemd/network" "$units"
    printf '[Match]\nType=ether\n\n[Network]\nDHCP=yes\n' > "$added/etc/systemd/network/20-wired.network"
    ln -s /usr/lib/systemd/system/systemd-networkd.service "$units/"
    [ -z "$wifi" ] || add_wifi "$1"
    (cd "$added" && bsdtar --uid 0 --gid 0 --format newc -cf - etc usr) | xz -9 --check=crc32 > "$work/added.cpio.xz"
    ukify build --initrd="$work/added.cpio.xz" --output="$work/network.addon.efi" > /dev/null
}

add() {
    [ -e "$image" ] || error 'the package cachyos-recovery is not installed'
    esp=$(find_esp) || error 'the recovery image is not in the EFI system partition'
    # those of an older image would not fit this one
    rm -f "$esp/$addon"
    build "$(kernel_version < "$image")" "$1"
    mkdir -p "$esp/${addon%/*}"
    cp "$work/network.addon.efi" "$esp/$addon"
    # where the computer starts only what is signed, the add-on has to be too
    if command -v sbctl > /dev/null && [ -d /var/lib/sbctl/keys ]; then
        sbctl sign "$esp/$addon"
    fi
    if [ -n "$wifi" ]; then
        printf '  -> The recovery image has the network: over a cable by itself, over Wi-Fi with "Ctrl+Alt+F2"\n'
    else
        printf '  -> The recovery image has the network over a cable; for Wi-Fi the package iwd is missing\n'
    fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/recovery-network.XXXXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

case ${1:-${SCRIPT_WHEN:-}} in
    download)
        # the package that brings the image is among the downloaded ones
        for package in "$SCRIPT_FILES"/../packages/cachyos-recovery-[0-9]*.pkg.tar.zst; do
            [ -e "$package" ] || error 'the install does not bring the recovery image'
            tar --zstd -xOf "$package" "${image#/}" | kernel_version > "$work/version"
        done
        [ -s "$work/version" ] || error 'could not tell which kernel the recovery image has'
        fetch "$(cat "$work/version")" "$SCRIPT_FILES"
        ;;
    end)
        mkdir -p "${self%/*}" "${hook%/*}"
        cp "$0" "$self"
        chmod 755 "$self"
        cat > "$hook" << END
[Trigger]
Type = Package
Operation = Install
Operation = Upgrade
Target = cachyos-recovery

[Action]
Description = Adding the network to the recovery image...
When = PostTransaction
Exec = $self update
END
        add "$SCRIPT_FILES"
        ;;
    update)
        fetch "$(kernel_version < "$image")" "$work"
        add "$work"
        ;;
    remove)
        if esp=$(find_esp); then
            rm -f "$esp/$addon"
        fi
        rm -f "$hook" "$self"
        ;;
    *)
        error "usage: $0 update | remove"
        ;;
esac
