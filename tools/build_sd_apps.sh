#!/bin/bash
#
# Rebuild every app in applications_user/ against the current T-Embed
# firmware build and put each result where the same file already sits in
# sdcard/ (apps keep their curated folders). Plugins (.fal) go into
# sdcard/apps_assets/<appid>/plugins/ when that folder exists.
#
# Needs: ESP-IDF environment, a finished firmware build in build_t_embed/.
# Usage: tools/build_sd_apps.sh            (all apps)
#        tools/build_sd_apps.sh wardriver  (selected apps)
#
# A file with no existing place on the card is reported and left out; an
# app that fails to build keeps its committed .fap. Exit status is non-zero
# if any app failed.

set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build_t_embed/fap"
SD="$ROOT/sdcard"
LOGS="$ROOT/build_t_embed/sd_apps_logs"
mkdir -p "$LOGS"

if [ ! -d "$ROOT/build_t_embed/config" ]; then
    echo "build_t_embed/config missing: build the T-Embed firmware first" >&2
    exit 2
fi

if [ $# -gt 0 ]; then APPS=("$@"); else
    APPS=()
    for d in "$ROOT"/applications_user/*/; do
        if [ -f "$d/application.fam" ]; then
            APPS+=("$(basename "$d")")
        else
            # Repos that keep the app one folder down (FindMyFlipper/FindMyFlipper,
            # flipper-zero_authenticator/totp). Skipping them shipped stale .faps.
            for n in "$d"*/application.fam; do
                [ -f "$n" ] && APPS+=("$(basename "$d")/$(basename "$(dirname "$n")")")
            done
        fi
    done
fi

failed=()
installed=0
unplaced=()

place() { # <built file> -> existing path in sdcard/ with the same name
    local f="$1" name hits
    name="$(basename "$f")"
    mapfile -t hits < <(find "$SD" -type f -name "$name")
    if [ "${#hits[@]}" -eq 1 ]; then
        cp "$f" "${hits[0]}"
        installed=$((installed + 1))
    elif [ "${#hits[@]}" -eq 0 ]; then
        unplaced+=("$name")
    else
        echo "  ambiguous: $name has ${#hits[@]} copies on the card, not replaced"
    fi
}

for app in "${APPS[@]}"; do
    dir="$ROOT/applications_user/$app"
    appid=$(grep -o 'appid="[^"]*"' "$dir/application.fam" | head -1 | cut -d'"' -f2)
    [ -z "$appid" ] && appid="$app"
    rm -f "$OUT/$appid.fap"
    rm -rf "$OUT/${appid}_assets"
    if ! "$ROOT/buildFap.sh" "$dir" > "$LOGS/${app//\//_}.log" 2>&1 || [ ! -f "$OUT/$appid.fap" ]; then
        echo "FAIL $app (log: build_t_embed/sd_apps_logs/${app//\//_}.log)"
        grep -m3 -E "error|Error" "$LOGS/${app//\//_}.log" | sed 's/^/  /'
        failed+=("$app")
        continue
    fi
    echo "OK   $app"
    place "$OUT/$appid.fap"
    if [ -d "$OUT/${appid}_assets/plugins" ] && [ -d "$SD/apps_assets/$appid/plugins" ]; then
        for fal in "$OUT/${appid}_assets/plugins/"*.fal; do
            [ -f "$fal" ] || continue
            cp "$fal" "$SD/apps_assets/$appid/plugins/"
            installed=$((installed + 1))
        done
    fi
done

echo "Installed $installed file(s) into sdcard/."
[ ${#unplaced[@]} -gt 0 ] && echo "Not on the card (left out): ${unplaced[*]}"
if [ ${#failed[@]} -gt 0 ]; then
    echo "Failed: ${failed[*]}"
    exit 1
fi
