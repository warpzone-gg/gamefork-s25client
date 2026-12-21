# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Warpzone replays (ROADMAP B11) of a network test: every client in ROLES recorded exactly one .wzreplay in its home
# folder WORK/<role>; each one must play in sync with ai-battle --check-wz-replay on every installation in ROLES and
# reach at least MIN_TICKS. WZ_MIN_SLOT_CHANGES (optional variable): slot state changes each replay must apply.
function(check_wz_replays aiBattle work minTicks)
    set(roles ${ARGN})
    if(NOT DEFINED WZ_MIN_SLOT_CHANGES)
        set(WZ_MIN_SLOT_CHANGES 0)
    endif()
    foreach(role IN LISTS roles)
        file(GLOB replay ${work}/${role}/.s25rttr/REPLAYS/*.wzreplay)
        list(LENGTH replay numReplays)
        if(NOT numReplays EQUAL 1)
            message(FATAL_ERROR "${role} recorded ${numReplays} Warpzone replays, not 1")
        endif()
        foreach(home IN LISTS roles)
            execute_process(COMMAND ${CMAKE_COMMAND} -E env HOME=${work}/${home} ${aiBattle} --check-wz-replay ${replay}
                            RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE err)
            if(NOT result EQUAL 0 OR NOT output MATCHES "Replay in sync: ([0-9]+) ticks")
                message(FATAL_ERROR "${role}'s replay on ${home}'s installation (${result}):\n${output}\n${err}")
            endif()
            if(CMAKE_MATCH_1 LESS minTicks)
                message(FATAL_ERROR "${role}'s replay has ${CMAKE_MATCH_1} ticks, the game ran to ${minTicks}")
            endif()
            set(ticks ${CMAKE_MATCH_1})
            if(NOT output MATCHES "Slot changes: ([0-9]+)" OR CMAKE_MATCH_1 LESS WZ_MIN_SLOT_CHANGES)
                message(FATAL_ERROR "${role}'s replay applied '${CMAKE_MATCH_1}' slot changes, expected ${WZ_MIN_SLOT_CHANGES}")
            endif()
            message(STATUS "${role}'s Warpzone replay on ${home}: in sync, ${ticks} ticks, ${CMAKE_MATCH_1} slot changes")
        endforeach()
    endforeach()
endfunction()

# The client's own replay viewer (ROADMAP B11b, coop-net watch = GameClient::StartWzReplay): ROLE's replay plays to
# its end in sync on the installation of every role in ARGN, going back from GF seekFrom to seekTo on the way (start
# over and run forward must reach the same world). On the first one also: a world that diverges must be reported.
function(check_wz_replay_viewer coopNet work role seekFrom seekTo)
    file(GLOB replay ${work}/${role}/.s25rttr/REPLAYS/*.wzreplay)
    set(viewer ${coopNet} watch --port 0 --maxGF 0 --timeout 120 --wz-replay ${replay})
    foreach(home IN LISTS ARGN)
        execute_process(COMMAND ${CMAKE_COMMAND} -E env HOME=${work}/${home} ${viewer} --seek-from ${seekFrom}
                                --seek-to ${seekTo}
                        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE err)
        if(NOT result EQUAL 0 OR NOT output MATCHES "Back from GF ${seekFrom} to ${seekTo}"
           OR NOT output MATCHES "Watched in sync: ([0-9]+) GF")
            message(FATAL_ERROR "Viewer: ${role}'s replay on ${home}'s installation (${result}):\n${output}\n${err}")
        endif()
        message(STATUS "Viewer: ${role}'s replay on ${home}: in sync to GF ${CMAKE_MATCH_1}, seek back ok")
    endforeach()
    list(GET ARGN 0 home)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env HOME=${work}/${home} ${viewer} --desync-at ${seekTo}
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE err)
    if(NOT result EQUAL 3 OR NOT output MATCHES "Replay ASYNC: Warning")
        message(FATAL_ERROR "Viewer: a diverged world was not reported (${result}):\n${output}\n${err}")
    endif()
endfunction()
