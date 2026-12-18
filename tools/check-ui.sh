#!/bin/bash
# check-ui.sh <libew_gls.so> [dji_glasses]: does this firmware's UI have what the mod needs? Runs on
# the PC and only reads the two files (README, "First test on a Goggles N3"). Keep them out of this
# repository. Exit code 1: something needed is missing.
# SPDX-License-Identifier: AGPL-3.0-or-later
lib=$1 app=$2
[ -r "$lib" ] || { echo "usage: check-ui.sh <libew_gls.so> [dji_glasses]" >&2; exit 2; }
for t in llvm-nm aarch64-linux-gnu-nm nm; do command -v $t >/dev/null && { NM=$t; break; }; done
for t in aarch64-linux-gnu-objdump llvm-objdump llvm-objdump-18; do command -v $t >/dev/null && { OD=$t; break; }; done
syms=$(mktemp); trap 'rm -f "$syms"' EXIT
$NM -D -S "$lib" > "$syms" || exit 2        # also what it imports: EwGetAutoObject is the runtime library's

bad=0
while read -r _ key name; do
    name=${name//\"/}
    if grep -q " $name\$" "$syms"; then echo "ok       $name"
    else case $key in
        TG_PROXIMITY_*|TG_IDLE_SET_STATE) echo "missing  $name (not needed)" ;;
        *) echo "MISSING  $name"; bad=1 ;;
    esac; fi
done < <(grep -E '^#define TG_(IDLE|LIGHT|AIRCRAFT|PROXIMITY)_[A-Z_]+ "' "$(dirname "$0")/../gen/tg_screenoff_contract.h")

# The values DJI's own code passes to the switch: first for "taken off", then for "put on"
read -r at size < <(awk '$4 == "DuPowerManagementIdleManager_OnSetAway" { print $1, $2 }' "$syms")
if [ -n "$at" ] && [ -n "$OD" ]; then
    used=$($OD -d --start-address=$((16#$at)) --stop-address=$((16#$at + 16#$size)) "$lib" |
        grep -B4 'DeviceDisplayBackLightControl_OnSetMode' | grep -oE 'w1, .*#0x[0-9a-f]+' | grep -oE '0x[0-9a-f]+' | tr '\n' ' ')
    echo; echo "DJI's own use of the switch, taken off then put on: ${used:-not found} (expected 0x2 0x3)"
    [ "$used" = "0x2 0x3 " ] || bad=1
fi
if [ -r "$app" ]; then
    echo; echo "dji_glasses' messages about the light (expected: setting backlight off, setting backlight on):"
    strings -n 8 "$app" | grep -iE 'backlight (off|on)\b|set_backlight_control' | sort -u | sed 's/^/  /' | grep . || { echo "  none"; bad=1; }
fi
exit $bad
