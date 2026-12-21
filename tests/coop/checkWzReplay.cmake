# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Warpzone replays (ROADMAP B11): records a headless game as a .wzreplay, plays it with ai-battle --check-wz-replay
# (libwarpzone's player compares every recorded checksum) and fails unless it stays in sync and ends in the same
# state. Then plays it with a different seed, which must be reported as a desync.
# Usage: cmake -DAI_BATTLE=<exe> -DARGS=<ai-battle arguments separated by |> -DREPLAY=<file> -DMAP=<map> -DLUA=<lua>
#        -P checkWzReplay.cmake

string(REPLACE "|" ";" ARGS "${ARGS}")
file(REMOVE "${REPLAY}")

execute_process(COMMAND ${AI_BATTLE} ${ARGS} --wz-replay ${REPLAY} RESULT_VARIABLE result OUTPUT_VARIABLE output
                ERROR_VARIABLE err)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Recording failed (${result}):\n${output}\n${err}")
endif()
string(REGEX MATCH "Final state: [^\n]*" recorded "${output}")
if(NOT recorded OR NOT EXISTS "${REPLAY}")
    message(FATAL_ERROR "Recording printed no final state or wrote no replay:\n${output}")
endif()

# The test map is not in a data folder, so say where it is (a player's replay finds it by its id)
set(where --map ${MAP} --lua ${LUA})
execute_process(COMMAND ${AI_BATTLE} --check-wz-replay ${REPLAY} ${where} RESULT_VARIABLE result
                OUTPUT_VARIABLE output ERROR_VARIABLE err)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Replay check failed (${result}):\n${output}\n${err}")
endif()
string(REGEX MATCH "Final state: [^\n]*" replayed "${output}")
if(NOT recorded STREQUAL replayed)
    message(FATAL_ERROR "Replay ended in a different state:\n  recorded ${recorded}\n  replayed ${replayed}")
endif()
string(REGEX MATCH "Replay in sync: [^\n]*" inSync "${output}")

execute_process(COMMAND ${AI_BATTLE} --check-wz-replay ${REPLAY} ${where} --random_init 424242 RESULT_VARIABLE result
                OUTPUT_VARIABLE output ERROR_VARIABLE err)
if(NOT result EQUAL 3 OR NOT output MATCHES "Replay ASYNC")
    message(FATAL_ERROR "A replay with the wrong seed was not reported as a desync (${result}):\n${output}\n${err}")
endif()

# Without the map the replay cannot start, and says so
execute_process(COMMAND ${AI_BATTLE} --check-wz-replay ${REPLAY} RESULT_VARIABLE result OUTPUT_VARIABLE output
                ERROR_VARIABLE err)
if(NOT result EQUAL 1 OR NOT err MATCHES "is not in this installation")
    message(FATAL_ERROR "A replay without its map did not fail cleanly (${result}):\n${output}\n${err}")
endif()
message(STATUS "${inSync}, ${recorded}")
