# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Leader hand-over (doc/coop/SharedPlayerSlot.md step 5): a host, a second player and a member of that second player.
# The second player's client leaves; its member must take over player 1 as its own client instead of being dropped,
# order a woodcutter for it afterwards, and stay in sync with the host to MAX_GF; player 1 stays human.
# Inputs: COOP_NET, MAP, PORT, MAX_GF, WORK, MODE (game: the leader leaves at GF 400; behind: the same, but the member
# stalled shortly before and is behind then; ahead: the leader stalls right before it leaves, so the member is ahead;
# lobby: the leader leaves the lobby before the start)
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/host ${WORK}/leader ${WORK}/member)
set(common --port ${PORT} --maxGF ${MAX_GF} --timeout 150 --trace 20)
set(leaveAt 400)
set(memberArgs --build-at 600)
set(leaderArgs)
if(MODE STREQUAL "ahead")
    set(leaderArgs --stall-at 399)
elseif(MODE STREQUAL "lobby")
    set(leaveAt 0)
elseif(MODE STREQUAL "behind")
    list(APPEND memberArgs --stall-at 380)
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/host USER=coop ${COOP_NET} host ${common} --map ${MAP} --ai aijh
            --players 2 --members 1 --take-over --out ${WORK}/host.txt --log ${WORK}/host.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/leader USER=coop ${COOP_NET} join ${common} --name Leader
            --after ${WORK}/host.txt.connected --leave-at ${leaveAt} ${leaderArgs}
            --out ${WORK}/leader.txt --wait-for ${WORK}/host.txt --log ${WORK}/leader.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/member USER=coop ${COOP_NET} join ${common} --name Member --member-of 1
            --after ${WORK}/leader.txt.connected ${memberArgs}
            --out ${WORK}/member.txt --wait-for ${WORK}/host.txt --log ${WORK}/member.log
    RESULTS_VARIABLE results
    ERROR_VARIABLE errors)
message(STATUS "Exit codes (host leader member): ${results}\n${errors}")
foreach(role IN ITEMS host leader member)
    if(EXISTS ${WORK}/${role}.log)
        file(READ ${WORK}/${role}.log log)
        string(REGEX MATCHALL "[^\n]*(Async|error|Error|member|Member|Ordered|took over|play player)[^\n]*" important
               "${log}")
        message(STATUS "${role}: ${important}")
    endif()
endforeach()
foreach(result IN LISTS results)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Expected every process to exit with 0")
    endif()
endforeach()
file(READ ${WORK}/leader.txt leaderResult)
if(NOT leaderResult MATCHES "^Left the (game at GF [0-9]+|lobby) as player 1")
    message(FATAL_ERROR "The leader did not leave as player 1: ${leaderResult}")
endif()
file(READ ${WORK}/host.log hostLog)
if(NOT hostLog MATCHES "Leader left player 1, its member Member took over")
    message(FATAL_ERROR "The server did not hand player 1 over to its member")
endif()
# Each mode must reach the case it is about
if(MODE STREQUAL "behind" OR MODE STREQUAL "ahead")
    if(NOT hostLog MATCHES "Hand-over of player 1: leader sent ([0-9]+) command sets, its member ([0-9]+)")
        message(FATAL_ERROR "No hand-over counts in the host log")
    endif()
    if(MODE STREQUAL "behind" AND NOT CMAKE_MATCH_2 LESS CMAKE_MATCH_1)
        message(FATAL_ERROR "The member was not behind: ${CMAKE_MATCH_0}")
    elseif(MODE STREQUAL "ahead" AND NOT CMAKE_MATCH_2 GREATER CMAKE_MATCH_1)
        message(FATAL_ERROR "The member was not ahead: ${CMAKE_MATCH_0}")
    endif()
endif()
foreach(role IN ITEMS host member)
    file(READ ${WORK}/${role}.txt result)
    if(NOT result MATCHES "State at GF ${MAX_GF}: ([^\n]*)\nPlayers at GF ${MAX_GF}: ([^\n]*)\nOur player ([^\n]*)")
        message(FATAL_ERROR "${role} printed no state at GF ${MAX_GF}: ${result}")
    endif()
    set(state_${role} "${CMAKE_MATCH_1}")
    set(players_${role} "${CMAKE_MATCH_2}")
    set(us_${role} "${CMAKE_MATCH_3}")
    message(STATUS "${role}: ${state_${role}} |${players_${role}} | ${us_${role}}")
endforeach()
if(NOT state_member STREQUAL state_host)
    message(FATAL_ERROR "The member is out of sync with the host")
endif()
if(NOT players_host MATCHES " p1 Member human;" OR NOT players_member STREQUAL players_host)
    message(FATAL_ERROR "Player 1 is not the member's human tribe everywhere: ${players_host} / ${players_member}")
endif()
if(NOT us_member STREQUAL "1 as its client")
    message(FATAL_ERROR "The member does not play player 1 as its client: ${us_member}")
endif()
# The order it gave after the hand-over, as player 1, is in both worlds
if(NOT state_host MATCHES "woodcutters [0-9]+ [1-9]")
    message(FATAL_ERROR "The member's woodcutter for player 1 is missing: ${state_host}")
endif()
