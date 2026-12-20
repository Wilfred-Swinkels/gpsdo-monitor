#!/bin/bash
# pi-file-backup.sh -- runs ON THE PI. Collects everything that is needed to
# rebuild the GPSDO Pi but is NOT in the Git repository, into one .tar.gz.
#
#   bash pi-file-backup.sh /tmp/gpsdo-pi-files.tar.gz
#
# Normally started from the PC by scripts/backup-pi-files.ps1 (which copies
# the archive to the NAS). Write the archive to /tmp: that is a tmpfs, so the
# SD card is not written to. ASCII only, on purpose (it is piped through
# Windows tools).
#
# What goes in:
#   - boot/system config: config.txt, cmdline.txt, chrony PPS config, the
#     gpsdo-monitor systemd unit, /etc/modules, fstab, hostname
#   - app data: the saved GNSS Time-Mode position, lamp_history.csv
#   - the user's authorized_keys and labwc environment
#   - generated info: installed-package list, `dpkg -V` (corrupt system
#     files), git revision/status of the clone, OS and throttling info
#
# What is deliberately NOT in it (secrets): Wi-Fi passwords
# (/etc/NetworkManager/system-connections), SSH private/host keys, shell
# history. The full SD image has those if you ever need them.

set -euo pipefail

out="${1:?usage: pi-file-backup.sh <output.tar.gz>}"
user="${GPSDO_USER:-wilfred}"
home="$(getent passwd "$user" | cut -d: -f6)"
repo="${GPSDO_REPO:-$home/gpsdo-monitor}"

SUDO=""
[ "$(id -u)" -ne 0 ] && SUDO="sudo -n"

stage="$(mktemp -d /tmp/gpsdo-backup.XXXXXX)"
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/backup-info"
info="$stage/backup-info"

# --- generated information -------------------------------------------------
{
    echo "date:      $(date -Is)"
    echo "hostname:  $(hostname)"
    echo "kernel:    $(uname -a)"
    grep -E '^(PRETTY_NAME|VERSION_ID)=' /etc/os-release || true
    echo "uptime:    $(uptime -p)"
    echo "throttled: $(vcgencmd get_throttled 2>/dev/null || echo n/a)"
    echo "service:   $(systemctl is-active gpsdo-monitor 2>/dev/null || true)"
} > "$info/system.txt"

apt-mark showmanual            > "$info/apt-manual-packages.txt"  2>/dev/null || true
dpkg --get-selections          > "$info/dpkg-selections.txt"      2>/dev/null || true

if [ -d "$repo/.git" ]; then
    {
        echo "revision: $(git -C "$repo" rev-parse HEAD)"
        echo "branch:   $(git -C "$repo" rev-parse --abbrev-ref HEAD)"
        echo "--- git status --short"
        git -C "$repo" status --short
        echo "--- git diff (tracked files, uncommitted)"
        git -C "$repo" diff
    } > "$info/git-state.txt" 2>&1 || true
fi

# Corrupt-file check (config files, which change on purpose, are left out).
# A bad libstdc++ once made every program crash -- this finds that early.
# /usr/lib/modprobe.d/g_ether.conf is a known harmless local change (USB
# gadget config of Raspberry Pi OS) -- ignored so a warning means something.
$SUDO dpkg -V 2>&1 | grep -v ' c /' | grep -v '/usr/lib/modprobe.d/g_ether.conf' \
    > "$info/dpkg-verify.txt" || true
bad="$(wc -l < "$info/dpkg-verify.txt")"

# --- files to archive (only those that exist) ---------------------------------
candidates=(
    /boot/firmware/config.txt
    /boot/firmware/cmdline.txt
    /etc/chrony/conf.d
    /etc/systemd/system/gpsdo-monitor.service
    /etc/modules
    /etc/fstab
    /etc/hostname
    "$home/.local/share/gpsdo_app"
    "$home/.config/labwc"
    "$home/.ssh/authorized_keys"
    "$home/.bashrc"
    "$repo/lamp_history.csv"
)
paths=()
for p in "${candidates[@]}"; do
    [ -e "$p" ] && paths+=("${p#/}")
done

# tar -C / so the archive keeps absolute-style paths (home/..., etc/...);
# the generated info is added from the staging dir.
$SUDO tar -czf "$out" \
    -C / "${paths[@]}" \
    -C "$stage" backup-info
$SUDO chown "$(id -u):$(id -g)" "$out"
chmod 600 "$out"

# Self-check: the archive must be readable end to end.
tar -tzf "$out" > /dev/null

echo "archive:   $out ($(stat -c %s "$out") bytes, $(( ${#paths[@]} )) paths + backup-info)"
if [ "$bad" -gt 0 ]; then
    echo "WARNING:   dpkg -V reports $bad changed system file(s) (see backup-info/dpkg-verify.txt):" >&2
    head -n 10 "$info/dpkg-verify.txt" >&2
else
    echo "dpkg -V:   clean"
fi
