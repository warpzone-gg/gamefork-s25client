# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Warpzone replay stats and events (ROADMAP B11d): records a headless game in which player 2 gives up in frame 300
# (headless/surrender.lua; the game ends with player 1's victory in that frame, tick 299), plays it with ai-battle
# --check-wz-replay and checks what the viewer's charts and timeline get: land/soldiers/buildings of both seats every
# 200 frames and at the victory, a "defeated" event for seat 1 and a "victory" event for seat 0 at that tick.
# Usage: cmake -DAI_BATTLE=<exe> -DARGS=<ai-battle arguments separated by |> -DREPLAY=<file> -DMAP=<map> -DLUA=<lua>
#        -P checkWzReplayStats.cmake

string(REPLACE "|" ";" ARGS "${ARGS}")
file(REMOVE "${REPLAY}")
execute_process(COMMAND ${AI_BATTLE} ${ARGS} --wz-replay ${REPLAY} RESULT_VARIABLE result OUTPUT_VARIABLE output
                ERROR_VARIABLE err)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Recording failed (${result}):\n${output}\n${err}")
endif()
execute_process(COMMAND ${AI_BATTLE} --check-wz-replay ${REPLAY} --map ${MAP} --lua ${LUA} RESULT_VARIABLE result
                OUTPUT_VARIABLE output ERROR_VARIABLE err)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Replay check failed (${result}):\n${output}\n${err}")
endif()
string(REGEX MATCH "Checking Warpzone replay [^\n]*" header "${output}")
string(REGEX MATCH "Replay stats: [^\n]*" stats "${output}")
string(REGEX MATCH "Replay events: [^\n]*" events "${output}")

foreach(key p1-land p1-soldiers p1-buildings p2-land p2-soldiers p2-buildings)
    if(NOT header MATCHES "\"key\":\"${key}\"")
        message(FATAL_ERROR "The header does not declare ${key}:\n${header}")
    endif()
    foreach(tick 0 200 299)
        if(NOT stats MATCHES "\\{\"tick\":${tick},\"key\":\"${key}\",\"value\":[0-9.]+\\}")
            message(FATAL_ERROR "No ${key} at tick ${tick}:\n${stats}")
        endif()
    endforeach()
endforeach()
# Seat 0 starts with land and soldiers; seat 1 has no land left after giving up
if(stats MATCHES "\"tick\":0,\"key\":\"p1-land\",\"value\":0[,.}]"
   OR stats MATCHES "\"tick\":0,\"key\":\"p1-soldiers\",\"value\":0[,.}]")
    message(FATAL_ERROR "Seat 0 has no land or soldiers at the start:\n${stats}")
endif()
if(NOT stats MATCHES "\"tick\":299,\"key\":\"p2-land\",\"value\":0(\\.0)?}")
    message(FATAL_ERROR "Seat 1 still has land after giving up:\n${stats}")
endif()
if(NOT events MATCHES "\\{\"tick\":299,\"kind\":\"defeated\",\"data\":\\{\"seat\":1\\}\\}")
    message(FATAL_ERROR "No defeat of seat 1 at tick 299:\n${events}")
endif()
if(NOT events MATCHES "\\{\"tick\":299,\"kind\":\"victory\",\"data\":\\{\"seats\":\\[0\\]\\}\\}")
    message(FATAL_ERROR "No victory of seat 0 at tick 299:\n${events}")
endif()
string(REGEX MATCH "Replay in sync: [^\n]*" inSync "${output}")
if(NOT inSync)
    message(FATAL_ERROR "Replay not in sync:\n${output}")
endif()
message(STATUS "${inSync}\n${events}")
