#!/bin/bash
# s25coop launcher. Runs the bundled game from wherever this folder was unpacked.
# The original Settlers II Gold files (DATA + GFX folders) are looked for, in this order:
#   $S25COOP_S2_DIR, ~/.local/share/s25coop/S2, share/s25rttr/S2 next to this script; then imported into
#   ~/.local/share/s25coop/S2 from $WARPZONE_DATA_S2_GOLD (the Warpzone launcher) or the Downloads folder.
# Keeping them outside the install folder means an update never touches them.
DIR=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
BASE="${XDG_DATA_HOME:-$HOME/.local/share}/s25coop"
GAME="$DIR"
REPORT_PART=game
export LD_LIBRARY_PATH="$DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# The game itself: bin/ on Linux, inside the app bundle on macOS.
CLIENT="$DIR/bin/s25client"
[ -x "$CLIENT" ] || CLIENT="$DIR/s25client.app/Contents/MacOS/s25client"

# Optional fault reports: only when a file report-url (one URL) sits next to the game. Releases do not ship one,
# so by default nothing is sent. Opt out: S25COOP_NO_REPORTS=1
# or an empty file $BASE/no-reports. Keep this function identical in install.sh.
json_str() { # stdin -> one JSON string (without quotes); invalid UTF-8 and control characters dropped
    { iconv -c -f UTF-8 -t UTF-8 2>/dev/null || cat; } | sed 's/\\/\\\\/g; s/"/\\"/g; s/\t/ /g' | tr -d '\000-\010\013-\037' | sed ':a;N;$!ba;s/\n/\\n/g'
}
report() { # report <title> <detail>: fire-and-forget, at most a few seconds, never fails the caller
    { [ -n "${S25COOP_NO_REPORTS:-}" ] || [ -e "$BASE/no-reports" ]; } && return 0
    local url os ver t="${1//$HOME/\~}"
    url=$(head -n1 "$GAME/report-url" 2>/dev/null) && [ -n "$url" ] || return 0
    t=$(printf "%s" "${t//$'\n'/ }" | sed "s#[0-9]\{1,3\}\(\.[0-9]\{1,3\}\)\{3\}#x.x.x.x#g")
    os=$(. /etc/os-release 2>/dev/null && echo "${PRETTY_NAME:-${NAME:-linux}}")
    ver=$(cat "$GAME/VERSION" 2>/dev/null || echo none)
    { printf '{"kind":"bug","title":"s25coop: %s",' "$(printf "%s" "${t:0:120}" | json_str)"
      printf '"source":"s25coop %s, %s, %s",' "$ver" "${REPORT_PART:-installer}" "$(printf "%s" "${os:-linux}" | json_str)"
      printf '"detail":"%s"}' "$(printf "%s" "$2" | tail -c 3500 |
          sed "s#$HOME#~#g; s#[0-9]\{1,3\}\(\.[0-9]\{1,3\}\)\{3\}#x.x.x.x#g" | json_str)"
    } | curl -fsS --max-time 8 -o /dev/null -X POST -H 'content-type: application/json' --data-binary @- "$url" 2>/dev/null
    return 0
}

find_s2() {
    for cand in "${S25COOP_S2_DIR:-}" "$BASE/S2" "$DIR/share/s25rttr/S2"; do
        if [ -n "$cand" ] && [ -d "$cand/DATA" ] && [ -d "$cand/GFX" ]; then
            export RTTR_GAME_DIR="$cand"
            return 0
        fi
    done
    return 1
}
# Started by the Warpzone launcher, which found the original files (an installed copy, a disc or the GOG
# installer) and names them in WARPZONE_DATA_S2_GOLD: import them without asking, on first start only.
wz="${WARPZONE_DATA_S2_GOLD:-}"
if [ -n "$wz" ] && [ -e "$wz" ] && ! find_s2; then
    echo "Importing the Settlers II files the Warpzone launcher found: $wz" >&2
    mkdir -p "$BASE"
    if [ -f "$DIR/s2-extract.py" ] && command -v python3 >/dev/null; then
        python3 "$DIR/s2-extract.py" extract "$BASE/S2" "$wz" 2>"$BASE/s2-extract.log"
        rc=$?
        cat "$BASE/s2-extract.log" >&2
        [ $rc -eq 1 ] && report "importing Settlers II from Warpzone failed" "$(tail -n 30 "$BASE/s2-extract.log")"
    fi
    # Could not copy them (no python3, disk full): use the found folder as it is.
    find_s2 || S25COOP_S2_DIR="$wz" find_s2
fi
# Not set up yet (started from the tarball, without install.sh): take the files from a Settlers II
# download in the Downloads folder, like the installer does.
if ! find_s2 && [ -f "$DIR/s2-extract.py" ] && command -v python3 >/dev/null; then
    dl=$(xdg-user-dir DOWNLOAD 2>/dev/null); { [ -n "$dl" ] && [ "$dl" != "$HOME" ]; } || dl="$HOME/Downloads"
    echo "Looking for Settlers II in $dl" >&2
    python3 "$DIR/s2-extract.py" auto "$BASE/S2" "$dl" "$HOME/Downloads" >/dev/null && find_s2
fi
if [ -z "${RTTR_GAME_DIR:-}" ]; then
    msg="The files of the original Settlers II Gold Edition are missing.\nPut the GOG installer (setup_the_settlers_2_gold_….exe) or a copy of the CD into your Downloads folder and start again.\nHelp: $BASE/settlers2-needed.html"
    mkdir -p "$BASE" && cp -f "$DIR/s2-help.html" "$BASE/settlers2-needed.html" 2>/dev/null && xdg-open "$BASE/settlers2-needed.html" >/dev/null 2>&1 &
    echo -e "$msg" >&2
    if command -v kdialog >/dev/null; then kdialog --error "$(echo -e "$msg")"
    elif command -v zenity >/dev/null; then zenity --error --no-wrap --text="$msg"
    fi 2>/dev/null
    exit 1
fi

# Some X servers (seen on Xvfb, 2026-11-07) fail GLX ("GLXBadContextTag"); SDL's EGL path works there. Once that
# happened, this computer starts with EGL from then on (delete $BASE/force-egl to try GLX again).
[ -e "$BASE/force-egl" ] && [ -z "${SDL_VIDEO_X11_FORCE_EGL:-}" ] && export SDL_VIDEO_X11_FORCE_EGL=1

# Not exec'd: the exit status and the tail of the output are what a crash report is made of.
cd "$DIR" || exit 1
out=$(mktemp "${TMPDIR:-/tmp}/s25coop.XXXXXX") || exec "$CLIENT" "$@"
"$CLIENT" "$@" 2>&1 | tee "$out"
rc=${PIPESTATUS[0]}
# 75: the game's X error handler saw a graphics extension request (GLX) fail.
if [ "$rc" -ne 0 ] && [ -z "${SDL_VIDEO_X11_FORCE_EGL:-}" ] \
    && { [ "$rc" -eq 75 ] || tail -n 20 "$out" | grep -q 'GLXBad\|GLX.*BadMatch\|failed request.*GLX'; }; then
    mkdir -p "$BASE" && touch "$BASE/force-egl"
    report "GLX failed, switched to EGL" "$(tail -n 20 "$out")"
    export SDL_VIDEO_X11_FORCE_EGL=1
    "$CLIENT" "$@" 2>&1 | tee "$out"
    rc=${PIPESTATUS[0]}
fi
# 130/143: closed with Ctrl+C or by Steam, not a fault. Neither is the display going away under the game (the
# session ended, Game Mode restarted): Xlib then ends the process with "X connection to ... broken".
if [ "$rc" -ne 0 ] && [ "$rc" -ne 130 ] && [ "$rc" -ne 143 ] \
    && ! tail -n 5 "$out" | grep -q '^X connection to .* broken'; then
    logs="${RTTR_USERDATA_DIR:-$HOME/.s25rttr}/LOGS"
    log=$(ls -t "$logs"/*.log 2>/dev/null | head -n 1)
    first=$(grep -m1 -iE 'error|exception|crash|fail' "$out" | cut -c1-100)
    report "game exited with $rc${first:+: $first}" "$(printf 'exit: %s\n\n--- output (tail)\n%s\n\n--- %s (tail)\n%s' \
        "$rc" "$(tail -n 40 "$out")" "${log:+${log##*/}}${log:-no RttR log}" "$(tail -n 40 "$log" 2>/dev/null)")"
fi
rm -f "$out"
exit "$rc"
