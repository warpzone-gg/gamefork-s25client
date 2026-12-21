# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# View toggle (ROADMAP 13d): co-players of one tribe on different machines tell each other where they look.
# Host (player 0), two members of player 0 (Anna, Ben) and a second player (Carl, player 1). Host, Anna and Carl send a
# view at GF 300; Ben sends none. At MAX_GF every process lists the views it got: each sees exactly the other
# connections of its own tribe that sent one, nobody sees another tribe's, and all stay in sync (views are no game data).
# Inputs: COOP_NET, MAP, PORT, MAX_GF, WORK
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/host ${WORK}/anna ${WORK}/ben ${WORK}/carl)
set(common --port ${PORT} --maxGF ${MAX_GF} --timeout 120 --trace 20)
set(joinCommon ${common} --after ${WORK}/host.txt.connected --wait-for ${WORK}/host.txt)
set(roles host anna ben carl)
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/host USER=coop ${COOP_NET} host ${common} --map ${MAP} --ai aijh
            --players 2 --members 2 --name Host --view-at 300:10,11 --out ${WORK}/host.txt --log ${WORK}/host.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/anna USER=coop ${COOP_NET} join ${joinCommon} --member-of 0
            --name Anna --view-at 300:20,21 --out ${WORK}/anna.txt --log ${WORK}/anna.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/ben USER=coop ${COOP_NET} join ${joinCommon} --member-of 0
            --connect-delay 2 --name Ben --out ${WORK}/ben.txt --log ${WORK}/ben.log
    COMMAND ${CMAKE_COMMAND} -E env HOME=${WORK}/carl USER=coop ${COOP_NET} join ${joinCommon} --connect-delay 4
            --name Carl --view-at 300:30,31 --out ${WORK}/carl.txt --log ${WORK}/carl.log
    RESULTS_VARIABLE results
    ERROR_VARIABLE errors)
message(STATUS "Exit codes (${roles}): ${results}\n${errors}")
foreach(result IN LISTS results)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Expected every process to exit with 0")
    endif()
endforeach()
set(expect_host "Anna@20,21;")
set(expect_anna "Host@10,11;")
set(expect_ben "Host@10,11; Anna@20,21;")
set(expect_carl "")
foreach(role IN LISTS roles)
    file(READ ${WORK}/${role}.txt result)
    if(NOT result MATCHES "State at GF ${MAX_GF}: ([^\n]*)")
        message(FATAL_ERROR "${role} printed no state at GF ${MAX_GF}: ${result}")
    endif()
    set(state_${role} "${CMAKE_MATCH_1}")
    if(NOT result MATCHES "Co-player views:([^\n]*)")
        message(FATAL_ERROR "${role} printed no co-player views: ${result}")
    endif()
    string(STRIP "${CMAKE_MATCH_1}" views)
    message(STATUS "${role} sees: '${views}'")
    if(NOT views STREQUAL expect_${role})
        message(FATAL_ERROR "${role} should see '${expect_${role}}', but sees '${views}'")
    endif()
    if(NOT state_${role} STREQUAL state_host)
        message(FATAL_ERROR "${role} is out of sync with the host")
    endif()
endforeach()
