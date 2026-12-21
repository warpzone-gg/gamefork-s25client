#!/bin/bash
# s25coop for PortMaster handhelds (aarch64: Anbernic RG 35XX H and friends; muOS, Knulli, ROCKNIX, ArkOS...).
# Copied into the port zip as "The Settlers II Coop.sh"; the game itself is in the folder s25coop/ next to it.
# The original Settlers II Gold files are not included: copy its DATA and GFX folders into ports/s25coop/S2/.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi
source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/s25coop"
cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

# Optional fault reports: only when a file report-url (one URL) sits next to the game; releases do not ship one.
# Opt out: an empty file conf/no-reports. Same payload as s25coop.sh on the desktop.
json_str() { # stdin -> one JSON string (without quotes); invalid UTF-8 and control characters dropped
    { iconv -c -f UTF-8 -t UTF-8 2>/dev/null || cat; } | sed 's/\\/\\\\/g; s/"/\\"/g; s/\t/ /g' | tr -d '\000-\010\013-\037' | sed ':a;N;$!ba;s/\n/\\n/g'
}
report() { # report <title> <detail>: fire-and-forget, never fails the caller
    [ -e "$GAMEDIR/conf/no-reports" ] && return 0
    command -v curl >/dev/null || return 0
    local url ver h=${HOME:-}
    [ ${#h} -gt 1 ] || h=/nonexistent  # HOME=/ (root on some firmware) must not turn every path into ~
    url=$(head -n1 "$GAMEDIR/report-url" 2>/dev/null) && [ -n "$url" ] || return 0
    ver=$(cat "$GAMEDIR/VERSION" 2>/dev/null || echo none)
    { printf '{"kind":"bug","title":"s25coop: %s",' "$(printf "%s" "${1:0:120}" | json_str)"
      printf '"source":"s25coop %s, portmaster, %s %s",' "$ver" "$(printf "%s" "${CFW_NAME:-?}" | json_str)" "$(printf "%s" "${DEVICE_NAME:-?}" | json_str)"
      printf '"detail":"%s"}' "$(printf "%s" "$2" | tail -c 3500 | sed "s#$h#~#g; s#[0-9]\{1,3\}\(\.[0-9]\{1,3\}\)\{3\}#x.x.x.x#g" | json_str)"
    } | curl -fsS --max-time 8 -o /dev/null -X POST -H 'content-type: application/json' --data-binary @- "$url" 2>/dev/null
    return 0
}

# The original files: ports/s25coop/S2/{DATA,GFX}, or DATA and GFX copied straight into ports/s25coop.
for cand in "$GAMEDIR/S2" "$GAMEDIR"; do
  if [ -d "$cand/DATA" ] && [ -d "$cand/GFX" ]; then export RTTR_GAME_DIR="$cand"; break; fi
done
if [ -z "${RTTR_GAME_DIR:-}" ]; then
  msg="The Settlers II files are missing.\nCopy the folders DATA and GFX of The Settlers II Gold Edition\ninto ports/s25coop/S2/ and start again."
  echo -e "$msg"
  for tty in /dev/tty0 /dev/tty1; do [ -w "$tty" ] && { printf '\033c'; echo -e "\n\n  $msg" | sed '2,$s/^/  /'; } > "$tty"; done
  sleep 8
  exit 1
fi

mkdir -p "$GAMEDIR/conf"
export RTTR_USERDATA_DIR="$GAMEDIR/conf"
# One game at a time on a handheld: no seamless warp standby (Warpzone).
export S25COOP_NO_SEAMLESS=1
export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH:-aarch64}${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
# Some unzip tools drop the executable bit.
[ -x "$GAMEDIR/bin/s25client" ] || $ESUDO chmod +x "$GAMEDIR/bin/s25client"
# The game reads the controller itself (menus included), so no gptokeyb key mapping.
pm_platform_helper "$GAMEDIR/bin/s25client" >/dev/null 2>&1
${S25COOP_EMULATOR:-} ./bin/s25client
rc=$?
# 130/137/143: closed with Ctrl+C, the firmware's kill hotkey or a TERM signal, not a fault.
if [ "$rc" -ne 0 ] && [ "$rc" -ne 130 ] && [ "$rc" -ne 137 ] && [ "$rc" -ne 143 ]; then
  report "game exited with $rc on a handheld" "$(tail -n 60 "$GAMEDIR/log.txt")"
fi
pm_finish
exit $rc
