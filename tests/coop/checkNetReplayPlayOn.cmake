# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Resume from a replay (ROADMAP 13c), online:
#   1. a host and a joining client play MAX_GF frames (the joiner orders a woodcutter); both record a .wzreplay.
#   2. the client's replay viewer (coop-net watch) plays the host's replay to PLAY_ON_AT and saves its world there,
#      as "Play on from here" does.
#   3. a host continues that save with a joining client (player 1 again) to PLAY_ON_AT + MAX_GF, in sync.
# The resumed game must start at PLAY_ON_AT with the replay's buildings, and both machines must stay in sync.
# Inputs: COOP_NET, MAP, PORT, MAX_GF, PLAY_ON_AT, WORK
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/host ${WORK}/join ${WORK}/host2 ${WORK}/join2)
math(EXPR port2 "${PORT} + 1")
math(EXPR maxGF2 "${PLAY_ON_AT} + ${MAX_GF}")
set(env ${CMAKE_COMMAND} -E env USER=coop)

function(run phase port maxGF hostArgs)
    execute_process(
        COMMAND ${env} HOME=${WORK}/host${phase} ${COOP_NET} host --port ${port} --maxGF ${maxGF} --timeout 120
                ${hostArgs} --out ${WORK}/host${phase}.txt --log ${WORK}/host${phase}.log
        COMMAND ${env} HOME=${WORK}/join${phase} ${COOP_NET} join --port ${port} --maxGF ${maxGF} --timeout 120
                --build-at 200 --after ${WORK}/host${phase}.txt.connected --wait-for ${WORK}/host${phase}.txt
                --out ${WORK}/join${phase}.txt --log ${WORK}/join${phase}.log
        RESULTS_VARIABLE results
        ERROR_VARIABLE errors)
    message(STATUS "Phase ${phase} exit codes (host join): ${results}\n${errors}")
    if(NOT results STREQUAL "0;0")
        message(FATAL_ERROR "Phase ${phase}: expected both processes to exit with 0")
    endif()
    foreach(role host join)
        file(READ ${WORK}/${role}${phase}.txt result)
        if(NOT result MATCHES "Reached GF [0-9]+ in sync")
            message(FATAL_ERROR "Phase ${phase}: ${role} did not reach GF ${maxGF} in sync: ${result}")
        endif()
    endforeach()
endfunction()

# The host's home of phase 1 is "host" (no suffix)
run("" ${PORT} ${MAX_GF} "--map;${MAP};--ai;aijh")

file(GLOB replay ${WORK}/host/.s25rttr/REPLAYS/*.wzreplay)
list(LENGTH replay numReplays)
if(NOT numReplays EQUAL 1)
    message(FATAL_ERROR "The host recorded ${numReplays} Warpzone replays, not 1")
endif()
execute_process(COMMAND ${env} HOME=${WORK}/host ${COOP_NET} watch --port 0 --maxGF 0 --timeout 120 --wz-replay ${replay}
                        --play-on-at ${PLAY_ON_AT} --play-on-save ${WORK}/playon.sav
                RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE err)
if(NOT result EQUAL 0 OR NOT output MATCHES "Saved to play on at GF ([0-9]+): checksum [0-9]+, woodcutters ([0-9 ]+)")
    message(FATAL_ERROR "Viewer: could not save the replay to play on (${result}):\n${output}\n${err}")
endif()
set(savedGF ${CMAKE_MATCH_1})
string(STRIP "${CMAKE_MATCH_2}" savedWoodcutters)
message(STATUS "Replay saved at GF ${savedGF}, woodcutters ${savedWoodcutters}")
if(NOT savedGF EQUAL PLAY_ON_AT)
    message(FATAL_ERROR "The replay was saved at GF ${savedGF}, not ${PLAY_ON_AT}")
endif()
if(NOT savedWoodcutters MATCHES "^[0-9]+ [1-9]")
    message(FATAL_ERROR "The joiner's woodcutter is not in the replay's world at GF ${savedGF}: ${savedWoodcutters}")
endif()
if(NOT EXISTS ${WORK}/playon.sav)
    message(FATAL_ERROR "The viewer saved nothing")
endif()

run(2 ${port2} ${maxGF2} "--savegame;${WORK}/playon.sav")
foreach(role host join)
    file(READ ${WORK}/${role}2.txt result)
    if(NOT result MATCHES "Started at GF ([0-9]+): checksum [0-9]+, woodcutters ([0-9 ]+)")
        message(FATAL_ERROR "${role}: no start state: ${result}")
    endif()
    string(STRIP "${CMAKE_MATCH_2}" woodcutters)
    if(NOT CMAKE_MATCH_1 EQUAL savedGF OR NOT woodcutters STREQUAL savedWoodcutters)
        message(FATAL_ERROR "${role}: the resumed game started at GF ${CMAKE_MATCH_1} with woodcutters ${woodcutters}, "
                            "the replay was saved at GF ${savedGF} with ${savedWoodcutters}")
    endif()
endforeach()
file(READ ${WORK}/host2.txt host)
file(READ ${WORK}/join2.txt join)
string(REGEX MATCH "State at GF ${maxGF2}: [^\n]*" hostState "${host}")
string(REGEX MATCH "State at GF ${maxGF2}: [^\n]*" joinState "${join}")
if(NOT hostState OR NOT hostState STREQUAL joinState)
    message(FATAL_ERROR "The resumed game is out of sync:\n${hostState}\n${joinState}")
endif()
message(STATUS "Resumed from the replay at GF ${savedGF}, in sync to GF ${maxGF2}: ${hostState}")
