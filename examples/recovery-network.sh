#!/bin/sh
# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-or-later

# An example of `[[scripts]]`: gives CachyOS's recovery image the network over a cable, which it comes without. It
# adds the drivers of the common network cards and asks for an address on every one of them (DHCP). In the settings:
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
# about 160 MB to download, of which about 2 MB go into the EFI system partition. When pacman updates the image, a
# hook of pacman downloads the drivers for the new one. In the installed system, as root:
#
#   /usr/local/lib/recovery-network update     does that by hand
#   /usr/local/lib/recovery-network remove     takes away all that this script added

set -eu

drivers='r8169 realtek e1000e igb igc atlantic alx tg3 r8152 ax88179_178a cdc_ether cdc_ncm'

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
        if curl -fsSL --retry 3 -o "$2/linux-lts.pkg.sig" "$url.sig" && curl -fsSL --retry 3 -o "$2/linux-lts.pkg" "$url"; then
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
    for driver in $drivers; do
        modprobe -d "$kernel" -S "$1" --show-depends "$driver" > "$work/files"
        awk '$1 == "insmod" {sub(/.*\/lib\/modules\//, "", $2); print $2}' "$work/files"
    done | sort -u > "$work/modules"
    while read -r module; do
        mkdir -p "$added/usr/lib/modules/${module%/*}"
        cp "$kernel/usr/lib/modules/$module" "$added/usr/lib/modules/$module"
    done < "$work/modules"
    cp "$kernel/usr/lib/modules/$1"/modules.* "$added/usr/lib/modules/$1/"

    units=$added/etc/systemd/system/cachyos-recovery.target.wants
    mkdir -p "$added/etc/systemd/network" "$units"
    printf '[Match]\nType=ether\n\n[Network]\nDHCP=yes\n' > "$added/etc/systemd/network/20-wired.network"
    ln -s /usr/lib/systemd/system/systemd-networkd.service "$units/"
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
    printf '  -> The recovery image has the network over a cable\n'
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
