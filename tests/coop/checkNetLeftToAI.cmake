# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# B7 online (ROADMAP item 10): a host and two clients; client 1 leaves at GF 400 and nobody takes its tribe over.
# MODE ai: the host lets the computer play that tribe (what "The computer plays for them" does), so player 1 builds
# woodcutters afterwards; MODE idle: the tribe idles and builds none. Either way client 2 stays in sync to MAX_GF.
# Inputs: COOP_NET, MAP, PORT, MAX_GF, WORK, MODE, AI_BATTLE (optional: check the Warpzone replays of host and
# stayer, whose recordings see player 1 change to the computer)
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/host ${WORK}/leaver ${WORK}/stayer)
set(common --port ${PORT} --maxGF ${MAX_GF} --timeout 180 --trace 200)
set(hostArgs)
if(MODE STREQUAL "ai")
    set(hostArgs --left-to-ai)
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/host USER=coop ${COOP_NET} host ${common} --map ${MAP} --players 3
            ${hostArgs} --out ${WORK}/host.txt --log ${WORK}/host.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/leaver USER=coop ${COOP_NET} join ${common} --name Leaver
            --after ${WORK}/host.txt.connected --leave-at 400 --out ${WORK}/leaver.txt --wait-for ${WORK}/host.txt
            --log ${WORK}/leaver.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/stayer USER=coop ${COOP_NET} join ${common} --name Stayer
            --after ${WORK}/leaver.txt.connected --out ${WORK}/stayer.txt --wait-for ${WORK}/host.txt
            --log ${WORK}/stayer.log
    RESULTS_VARIABLE results
    ERROR_VARIABLE errors)
message(STATUS "Exit codes (host leaver stayer): ${results}\n${errors}")
foreach(result IN LISTS results)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Expected every process to exit with 0")
    endif()
endforeach()
file(READ ${WORK}/leaver.txt leaverResult)
if(NOT leaverResult MATCHES "^Left the game at GF [0-9]+ as player 1")
    message(FATAL_ERROR "The leaver did not leave as player 1: ${leaverResult}")
endif()
file(READ ${WORK}/host.log hostLog)
if(MODE STREQUAL "ai" AND NOT hostLog MATCHES "Player 1 left at GF [0-9]+, the computer plays for it")
    message(FATAL_ERROR "The host did not hand player 1 to the computer")
elseif(MODE STREQUAL "idle" AND hostLog MATCHES "the computer plays for it")
    message(FATAL_ERROR "The host handed player 1 to the computer without being asked")
endif()
foreach(role IN ITEMS host stayer)
    file(READ ${WORK}/${role}.txt result)
    if(NOT result MATCHES "State at GF ${MAX_GF}: checksum ([0-9]+), woodcutters ([0-9]+) ([0-9]+) ([0-9]+)")
        message(FATAL_ERROR "${role} printed no state at GF ${MAX_GF}: ${result}")
    endif()
    set(state_${role} "${CMAKE_MATCH_0}")
    set(wood1_${role} "${CMAKE_MATCH_3}")
    message(STATUS "${role}: ${state_${role}}")
endforeach()
if(NOT state_stayer STREQUAL state_host)
    message(FATAL_ERROR "The remaining client is out of sync with the host")
endif()
if(MODE STREQUAL "ai" AND wood1_host EQUAL 0)
    message(FATAL_ERROR "The computer built nothing for player 1")
elseif(MODE STREQUAL "idle" AND NOT wood1_host EQUAL 0)
    message(FATAL_ERROR "The idle player 1 built woodcutters")
endif()
if(DEFINED AI_BATTLE)
    include(${CMAKE_CURRENT_LIST_DIR}/wzReplayCheck.cmake)
    # Player 1 left (and went to the computer): that is in the recording, not only in the commands
    set(WZ_MIN_SLOT_CHANGES 1)
    check_wz_replays(${AI_BATTLE} ${WORK} ${MAX_GF} host stayer)
    check_wz_replay_viewer(${COOP_NET} ${WORK} host 700 250 host stayer)
endif()
