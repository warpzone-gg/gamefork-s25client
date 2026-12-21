# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later

# s25coop headless tests (ROADMAP M0.5): ai-battle plays a map at full speed without video or audio,
# and a Lua script asserts on the game state. Exit code 2 = Lua error or failed assertion.
set(coopTestMap ${PROJECT_SOURCE_DIR}/tests/testData/maps/LuaFunctions.SWD)

# The Linux installer must migrate real binary Steam entries without affecting other games.
if(UNIX)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME CoopInstaller_SteamShortcut
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/coop/test-steam-shortcut.py)
    set_tests_properties(CoopInstaller_SteamShortcut PROPERTIES TIMEOUT 120
                         ENVIRONMENT "S25COOP_TEST_TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
endif()

# Optional further arguments: the AI of each player (default: two aijh)
function(coop_headless_args out script maxGF)
    set(ais ${ARGN})
    if(NOT ais)
        set(ais aijh aijh)
    endif()
    list(TRANSFORM ais PREPEND "--ai;")
    set(${out}
        --test --map ${coopTestMap} --lua ${CMAKE_CURRENT_SOURCE_DIR}/headless/${script} ${ais}
        --random_init 1 --random_ai_init 1 --maxGF ${maxGF}
        PARENT_SCOPE)
endfunction()

function(add_coop_headless_test name script maxGF)
    coop_headless_args(args ${script} ${maxGF} ${ARGN})
    add_test(NAME ${name} COMMAND ai-battle ${args} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endfunction()

add_coop_headless_test(CoopHeadless_Smoke smoke.lua 6000)
# ROADMAP 13g G1: a mission script adds a fourth slot to the three-player test map, with its own HQ
add_coop_headless_test(CoopHeadless_CoopSlots coopSlots.lua 3000 aijh aijh aijh aijh)
# Scripted input: player 0 does nothing on its own, the script builds for it
add_coop_headless_test(CoopHeadless_ScriptedInput scriptedInput.lua 6000 dummy aijh)
# The harness must notice a failing script, or a green run proves nothing. Matching the message rather than
# WILL_FAIL: a run that fails for another reason (map not found) must not count as a pass.
add_coop_headless_test(CoopHeadless_FailingScriptFails mustFail.lua 100)
set_tests_properties(CoopHeadless_FailingScriptFails PROPERTIES PASS_REGULAR_EXPRESSION "Lua error: .*expected failure")

coop_headless_args(determinismArgs smoke.lua 6000)
string(REPLACE ";" "|" determinismArgs "${determinismArgs}") # a ; would split the -D argument
add_test(NAME CoopHeadless_Deterministic
         COMMAND ${CMAKE_COMMAND} -DAI_BATTLE=$<TARGET_FILE:ai-battle> "-DARGS=${determinismArgs}" -P
                 ${CMAKE_CURRENT_SOURCE_DIR}/checkDeterminism.cmake
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# Replay regression: record the scripted-input game (AI and script commands) and replay it in sync
coop_headless_args(replayArgs scriptedInput.lua 6000 dummy aijh)
string(REPLACE ";" "|" replayArgs "${replayArgs}")
add_test(NAME CoopHeadless_ReplayInSync
         COMMAND ${CMAKE_COMMAND} -DAI_BATTLE=$<TARGET_FILE:ai-battle> "-DARGS=${replayArgs}"
                 -DREPLAY=${CMAKE_CURRENT_BINARY_DIR}/replayInSync.rpl -P ${CMAKE_CURRENT_SOURCE_DIR}/checkReplay.cmake
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# Warpzone replays (ROADMAP B11): the same game as a .wzreplay, played by libwarpzone's player in sync
if(RTTR_WARPZONE_DIR)
    add_test(NAME CoopHeadless_WzReplayInSync
             COMMAND ${CMAKE_COMMAND} -DAI_BATTLE=$<TARGET_FILE:ai-battle> "-DARGS=${replayArgs}"
                     -DREPLAY=${CMAKE_CURRENT_BINARY_DIR}/wzReplayInSync.wzreplay -DMAP=${coopTestMap}
                     -DLUA=${CMAKE_CURRENT_SOURCE_DIR}/headless/scriptedInput.lua
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/checkWzReplay.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    # B11d: stats and events for the viewer's charts (player 2 gives up, player 1 wins)
    coop_headless_args(wzStatsArgs surrender.lua 700)
    string(REPLACE ";" "|" wzStatsArgs "${wzStatsArgs}")
    add_test(NAME CoopHeadless_WzReplayStats
             COMMAND ${CMAKE_COMMAND} -DAI_BATTLE=$<TARGET_FILE:ai-battle> "-DARGS=${wzStatsArgs}"
                     -DREPLAY=${CMAKE_CURRENT_BINARY_DIR}/wzReplayStats.wzreplay -DMAP=${coopTestMap}
                     -DLUA=${CMAKE_CURRENT_SOURCE_DIR}/headless/surrender.lua
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/checkWzReplayStats.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

# Campaign mission smoke tests (ROADMAP M0.5b): each official mission loads with its own script and runs 30000 frames
# (about 25 game minutes) without a Lua error. The maps are original Settlers II data, which can never be in this
# repository or in public CI, so these exist only when a local S2 folder (with DATA and GFX) is configured.
set(RTTR_COOP_S2_DIR "" CACHE PATH "Original Settlers II folder (DATA, GFX) for local campaign tests")
if(RTTR_COOP_S2_DIR)
    # campaign;map folder;map;players on the map
    set(coopMissions
        "roman|MAPS|MISS200|1" "roman|MAPS|MISS201|2" "roman|MAPS|MISS202|3" "roman|MAPS|MISS203|3"
        "roman|MAPS|MISS204|3" "roman|MAPS|MISS205|3" "roman|MAPS|MISS206|2" "roman|MAPS|MISS207|3"
        "roman|MAPS|MISS208|3" "roman|MAPS|MISS209|3" "world|MAPS2|EUROPE|6" "world|MAPS2|NAMERICA|3"
        "world|MAPS2|SAMERICA|3" "world|MAPS2|GREEN|2" "world|MAPS2|AFRICA|4" "world|MAPS2|NASIA|4"
        "world|MAPS2|SASIA|3" "world|MAPS2|JAPAN|2" "world|MAPS2|AUSTRA|2"
        # Fan campaign shipped with its maps (folder "-": the campaign's own folder). MISS212 is a flight from two
        # hard AIs that the standing test AI cannot survive for 25 minutes, so its smoke run is shorter.
        "roman2|-|MISS210|2" "roman2|-|MISS211|3" "roman2|-|MISS212|4|12000" "roman2|-|MISS213|2"
        "roman2|-|MISS214|5" "roman2|-|MISS215|4" "roman2|-|MISS216|4" "roman2|-|MISS217|4" "roman2|-|MISS218|4"
        "roman2|-|MISS219|4")
    # Chapter order as in each campaign.lua's maps list
    set(coopChapters_roman MISS200 MISS201 MISS202 MISS203 MISS204 MISS205 MISS206 MISS207 MISS208 MISS209)
    set(coopChapters_world EUROPE AFRICA NAMERICA SAMERICA GREEN AUSTRA NASIA SASIA JAPAN)
    set(coopChapters_roman2 MISS210 MISS211 MISS212 MISS213 MISS214 MISS215 MISS216 MISS217 MISS218 MISS219)
    foreach(mission IN LISTS coopMissions)
        string(REPLACE "|" ";" mission "${mission}")
        list(GET mission 0 campaign)
        list(GET mission 1 folder)
        list(GET mission 2 map)
        list(GET mission 3 numPlayers)
        set(smokeGF 30000)
        list(LENGTH mission fields)
        if(fields GREATER 4)
            list(GET mission 4 smokeGF)
        endif()
        if(folder STREQUAL "-")
            set(mapFile ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/${campaign}/${map}.WLD)
        else()
            set(mapFile ${RTTR_COOP_S2_DIR}/DATA/${folder}/${map}.WLD)
        endif()
        set(ais "")
        foreach(i RANGE 1 ${numPlayers})
            list(APPEND ais --ai aijh)
        endforeach()
        add_test(NAME CoopMission_${campaign}_${map}
                 COMMAND ai-battle --test --objective none --map ${mapFile}
                         --lua ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/${campaign}/${map}.lua
                         --test-script ${CMAKE_CURRENT_SOURCE_DIR}/headless/missionSmoke.lua ${ais}
                         --random_init 1 --random_ai_init 1 --maxGF ${smokeGF}
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(CoopMission_${campaign}_${map} PROPERTIES ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}")

        # Campaign progress (ROADMAP M1): finishing the mission records exactly its own chapter (its index in the
        # campaign's map list) as completed
        list(FIND coopChapters_${campaign} ${map} chapter)
        string(REPEAT "." ${chapter} before)
        # Roman missions open only the next chapter, like the original (ROADMAP 14 OF1); others may open several
        set(after "[0-9]*")
        if(campaign STREQUAL "roman")
            set(after "1?")
        endif()
        add_test(NAME CoopCampaign_${campaign}_${map}
                 COMMAND ai-battle --test --objective none --map ${mapFile}
                         --lua ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/${campaign}/${map}.lua
                         --test-script ${CMAKE_CURRENT_SOURCE_DIR}/headless/missionComplete.lua ${ais}
                         --random_init 1 --random_ai_init 1 --maxGF 100
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(CoopCampaign_${campaign}_${map} PROPERTIES
            ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}"
            PASS_REGULAR_EXPRESSION "Campaign progress: ${campaign}=${before}2${after}[\r\n]+TEST PASSED")
    endforeach()

    # Mission walkthroughs: a script plays the mission as player 0 (a dummy AI) and asserts that the mission's own
    # triggers fire in order (buildings, occupied spots, geologist finds)
    add_test(NAME CoopWalkthrough_roman_MISS200
             COMMAND ${CMAKE_COMMAND} -DAI_BATTLE=$<TARGET_FILE:ai-battle>
                     -DMAP=${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS200.WLD
                     -DMISSION=${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/MISS200.lua
                     -DWALKTHROUGH=${CMAKE_CURRENT_SOURCE_DIR}/headless/miss200Walkthrough.lua
                     -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopWalkthrough_roman_MISS200
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/checkWalkthrough.cmake
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(CoopWalkthrough_roman_MISS200 PROPERTIES
        ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}" TIMEOUT 250)

    # ROADMAP 13g: the co-op variant (every player a tribe of their own). The same walkthrough wins it with another
    # human tribe on the map, allied; and any human tribe reaching the arc wins it, a closed slot cannot.
    add_test(NAME CoopWalkthrough_roman_coop_MISS200
             COMMAND ai-battle --test --objective none --map ${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS200.WLD
                     --lua ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/coop/MISS200.lua
                     --test-script ${CMAKE_CURRENT_SOURCE_DIR}/headless/miss200Walkthrough.lua
                     --ai dummy --ai dummy --ai none --ai none --ai none --ai none --ai none --teams "0,1"
                     --random_init 1 --random_ai_init 1 --maxGF 60000
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(CoopWalkthrough_roman_coop_MISS200 PROPERTIES
        ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}" TIMEOUT 250
        PASS_REGULAR_EXPRESSION "Campaign progress: roman=2[\r\n]+TEST PASSED")
    add_test(NAME CoopGoalShared_roman_coop_MISS200
             COMMAND ai-battle --test --objective none --map ${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS200.WLD
                     --lua ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/coop/MISS200.lua
                     --test-script ${CMAKE_CURRENT_SOURCE_DIR}/headless/coopGoalShared.lua
                     --ai aijh --ai aijh --ai none --ai none --ai none --ai none --ai none --teams "0,1"
                     --random_init 1 --random_ai_init 1 --maxGF 200
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(CoopGoalShared_roman_coop_MISS200 PROPERTIES
        ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}"
        PASS_REGULAR_EXPRESSION "Campaign progress: roman=2[\r\n]+TEST PASSED")
    # ROADMAP 13g: co-op variants played to the end (MISS200: its walkthrough above). Every human tribe is a strong
    # computer player that the test script steers towards the mission's goal spot and reinforces
    # (tests/coop/headless/coopVictory.lua); the enemies are hard AIs. The run ends when the mission is won.
    # mission|teams of the human tribes|frames|the players' AIs
    foreach(victory "MISS201|0,2,3,4|900000|aijh:strong;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS202|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS203|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS204|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS205|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS206|0,3,4,5|900000|aijh:strong;aijh:hard;none;aijh:strong;aijh:strong;aijh:strong"
                    "MISS207|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS208|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong"
                    "MISS209|0,3,4,5|900000|aijh:strong;aijh:hard;aijh:hard;aijh:strong;aijh:strong;aijh:strong")
        string(REPLACE "|" ";" victory "${victory}")
        list(GET victory 0 map)
        list(GET victory 1 teams)
        list(GET victory 2 frames)
        list(SUBLIST victory 3 -1 victoryAis)
        set(ais "")
        foreach(ai IN LISTS victoryAis)
            list(APPEND ais --ai ${ai})
        endforeach()
        add_test(NAME CoopVictory_roman_coop_${map}
                 COMMAND ai-battle --test --objective none --map ${RTTR_COOP_S2_DIR}/DATA/MAPS/${map}.WLD
                         --lua ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/coop/${map}.lua
                         --test-script ${CMAKE_CURRENT_SOURCE_DIR}/headless/coopVictory.lua ${ais} --teams ${teams}
                         --random_init 1 --random_ai_init 1 --maxGF ${frames}
                 WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(CoopVictory_roman_coop_${map} PROPERTIES
            ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}" TIMEOUT 1500
            PASS_REGULAR_EXPRESSION "coop victory: mission won.*TEST PASSED")
    endforeach()
    # ROADMAP 14 OF1: the plain MISS206 (one tribe, as the original plays it) is won by play too, so MISS205 needs no
    # extra unlock of chapter 7 any more. The wrapper gives coopVictory.lua the mission's goal spot (onOccupied 13,66).
    set(plainVictoryScript ${CMAKE_CURRENT_BINARY_DIR}/plainVictory_MISS206.lua)
    file(WRITE ${plainVictoryScript} "coopGoalSpot = {x = 13, y = 66}\ndofile(\"${CMAKE_CURRENT_SOURCE_DIR}/headless/coopVictory.lua\")\n")
    add_test(NAME CoopVictory_roman_MISS206
             COMMAND ai-battle --test --objective none --map ${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS206.WLD
                     --lua ${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/MISS206.lua
                     --test-script ${plainVictoryScript} --ai aijh:strong --ai aijh:hard --ai none
                     --random_init 1 --random_ai_init 1 --maxGF 900000
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(CoopVictory_roman_MISS206 PROPERTIES
        ENVIRONMENT "RTTR_GAME_DIR=${RTTR_COOP_S2_DIR}" TIMEOUT 1500
        PASS_REGULAR_EXPRESSION "coop victory: mission won.*TEST PASSED")
endif()

# Network test harness (ROADMAP M2 step 0): host + client processes over localhost, headless. Not on Windows: both
# processes would share one user folder there, and an async opens a message box (GameServer::SendAsyncLog).
if(NOT WIN32)
    set(coopNetMap ${PROJECT_SOURCE_DIR}/data/RTTR/MAPS/NEW/KARTE06-fix.swd)
    function(add_coop_net_test name port expect)
        cmake_parse_arguments(PARSE_ARGV 3 arg "WZ_REPLAY" "MATCH" "")
        string(REPLACE ";" "|" joinArgs "${arg_UNPARSED_ARGUMENTS}")
        set(matchArg)
        if(DEFINED arg_MATCH)
            set(matchArg "-DMATCH=${arg_MATCH}")
        endif()
        if(arg_WZ_REPLAY)
            list(APPEND matchArg -DAI_BATTLE=$<TARGET_FILE:ai-battle>)
        endif()
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=${port}
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DEXPECT=${expect}
                         "-DJOIN_ARGS=${joinArgs}" ${matchArg} -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetGame.cmake)
        set_tests_properties(${name} PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
    endfunction()
    add_coop_net_test(CoopNet_TwoClientsInSync 13710 0)
    if(RTTR_WARPZONE_DIR)
        # Both real clients record a .wzreplay (ROADMAP B11); each plays in sync on its own and the other installation
        add_coop_net_test(CoopNet_WzReplayInSync 13731 0 WZ_REPLAY --build-at 200)
        # Resume from a replay (ROADMAP 13c): the viewer saves the host's replay at GF 600, a host and a joiner play on
        # from that save, starting with the replay's world and in sync
        add_test(NAME CoopNet_ReplayPlayOn
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=13752
                         -DMAX_GF=1000 -DPLAY_ON_AT=600 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNet_ReplayPlayOn
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetReplayPlayOn.cmake)
        set_tests_properties(CoopNet_ReplayPlayOn PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
    endif()
    # The harness must catch a client whose world diverges, or a green run proves nothing
    add_coop_net_test(CoopNet_DesyncDetected 13711 3 --desync-at 300)
    # ... also in the last frames before the end: the run must not end before their checksums were compared
    add_coop_net_test(CoopNet_DesyncAtEndDetected 13712 3 --desync-at 999)
    # Start goods chosen per player in the lobby: the joiner (player 1) picks the minimal ones, the host keeps the
    # game's normal ones, and both worlds agree on it
    add_coop_net_test(CoopNet_StartWaresPerPlayer 13717 0 --start-wares minimal
        MATCH "Start goods: p0 boards 44 stones 68 helpers [1-9][0-9]*; p1 boards 2 stones 4 helpers 0;")

    # Members (M2 steps 1+2): a client that controls player 0 together with the host
    function(add_coop_member_test name port secondPlayer expect)
        string(REPLACE ";" "|" memberArgs "${ARGN}")
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=${port}
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DSECOND_PLAYER=${secondPlayer}
                         -DEXPECT=${expect} "-DMEMBER_ARGS=${memberArgs}" -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetMembers.cmake)
        set_tests_properties(${name} PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
    endfunction()
    add_coop_member_test(CoopNet_MemberOrders 13713 OFF sync)
    # The member first gets the free slot 1 and hands it back; then a normal player takes it
    add_coop_member_test(CoopNet_MemberAndSecondPlayer 13714 ON sync)
    # Nobody waits for a member: after 2 s without running it is dozens of NWFs behind and must catch up in sync
    add_coop_member_test(CoopNet_MemberFallsBehind 13716 OFF sync --stall-at 300)
    # A diverged member is caught by the server (its checksums against its leader's) and removed; the game goes on
    add_coop_member_test(CoopNet_MemberDesyncDetected 13715 OFF outofsync --desync-at 300)

    # View toggle (ROADMAP 13d): co-players of one tribe on other machines tell each other where they look; another
    # tribe never learns it
    add_test(NAME CoopNet_CoopViews
             COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=13760 -DMAX_GF=1000
                     -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNet_CoopViews -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetViews.cmake)
    set_tests_properties(CoopNet_CoopViews PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)

    # Leader hand-over (step 5): the second player's client leaves, its member plays player 1 on as its client
    foreach(mode IN ITEMS game behind ahead lobby)
        set(name CoopNet_TakeOver_${mode})
        if(mode STREQUAL "game")
            set(port 13741)
        elseif(mode STREQUAL "behind")
            set(port 13742)
        elseif(mode STREQUAL "ahead")
            set(port 13744)
        else()
            set(port 13743)
        endif()
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=${port}
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DMODE=${mode}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetTakeOver.cmake)
        set_tests_properties(${name} PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
    endforeach()

    # B7 online: a client leaves the running game and nobody takes its tribe over; the host lets the computer play it
    # (ai) or leaves it idle (idle); the remaining client stays in sync either way
    set(wzReplayArg)
    if(RTTR_WARPZONE_DIR)
        set(wzReplayArg -DAI_BATTLE=$<TARGET_FILE:ai-battle>)
    endif()
    foreach(mode IN ITEMS ai idle)
        if(mode STREQUAL "ai")
            set(port 13750)
        else()
            set(port 13751)
        endif()
        add_test(NAME CoopNet_LeftToAI_${mode}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=${port}
                         -DMAX_GF=4000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNet_LeftToAI_${mode} -DMODE=${mode}
                         ${wzReplayArg} -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetLeftToAI.cmake)
        set_tests_properties(CoopNet_LeftToAI_${mode} PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
    endforeach()

    # Authenticated members may issue game orders, but never host-management messages.
    foreach(mode IN ITEMS normal state swap settings)
        set(name CoopNet_MemberHostAuthorization_${mode})
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=13728
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DMODE=${mode}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetMemberAuthorization.cmake)
        set_tests_properties(${name} PROPERTIES TIMEOUT 100 RUN_SERIAL TRUE)
    endforeach()

    # The same real member connection succeeds normally, but cannot claim the host's spare AI slot locally.
    foreach(mode IN ITEMS normal extra)
        if(mode STREQUAL "normal")
            set(port 13718)
        else()
            set(port 13719)
        endif()
        set(name CoopNet_MemberLocalSlots_${mode})
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=${port}
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DMODE=${mode}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetMemberLocalSlots.cmake)
        # Allow a preceding independent invocation to release the port before this one's own timeout.
        set_tests_properties(${name} PROPERTIES TIMEOUT 400 RUN_SERIAL TRUE)
    endforeach()

    # A real ordinary solo save resumes online; saved AI tribes stay AI and a co-player orders for the human tribe.
    foreach(mode IN ITEMS sync desync desync-resave)
        set(name CoopNet_SoloSaveResume_${mode})
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=13730
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DMODE=${mode}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkSoloNetResume.cmake)
        set_tests_properties(${name} PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
    endforeach()

    # A save written by unmodified upstream RttR (tests/testData/saves) resumes online with a co-player in sync.
    add_test(NAME CoopNet_UpstreamSaveResume
             COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DPORT=13740
                     -DSAVE=${PROJECT_SOURCE_DIR}/tests/testData/saves/upstream-94af63d6-gf3000.sav -DFROM_GF=3000
                     -DRUN_GF=600 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNet_UpstreamSaveResume
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/checkUpstreamSaveNet.cmake)
    set_tests_properties(CoopNet_UpstreamSaveResume PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)

    # Members in the lobby (M2 step 3): switching from a slot, refusal, kick by the host
    function(add_coop_lobby_test name port mode)
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${coopNetMap} -DPORT=${port}
                         -DMAX_GF=1000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name} -DMODE=${mode}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetLobby.cmake)
        set_tests_properties(${name} PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
    endfunction()
    add_coop_lobby_test(CoopNet_LobbySwitch 13720 switch)
    add_coop_lobby_test(CoopNet_LobbyRefused 13721 refused)
    add_coop_lobby_test(CoopNet_LobbyKick 13722 kick)
    add_coop_lobby_test(CoopNet_LobbySwap 13723 swap)
    add_coop_lobby_test(CoopNet_LobbyJoinHost 13724 joinhost)
    if(RTTR_COOP_S2_DIR)
        # M2 step 4: the first official mission as a network game with a co-player (original data: local only)
        add_test(NAME CoopNetCampaign_roman_MISS200
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS200.WLD
                         -DLUA=${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/MISS200.lua -DGAME_DIR=${RTTR_COOP_S2_DIR}
                         -DPORT=13725 -DMAX_GF=2000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNetCampaign_roman_MISS200
                         -DMODE=campaign -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetLobby.cmake)
        set_tests_properties(CoopNetCampaign_roman_MISS200 PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
        # The same, won: the mission's final event fires in both processes, and the co-player's machine records the
        # campaign progress as well as the host's
        add_test(NAME CoopNetCampaignWin_roman_MISS200
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS200.WLD
                         -DLUA=${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/MISS200.lua -DGAME_DIR=${RTTR_COOP_S2_DIR}
                         -DPORT=13726 -DMAX_GF=2000 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNetCampaignWin_roman_MISS200
                         -DTEST_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/headless/missionComplete.lua
                         -DMODE=campaign -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetLobby.cmake)
        set_tests_properties(CoopNetCampaignWin_roman_MISS200 PROPERTIES TIMEOUT 200 RUN_SERIAL TRUE)
        # Save and resume with the same group (M2 step 6): the saved game continues with the co-player, who still
        # plays the host's tribe; the mission can still be won
        add_test(NAME CoopNetCampaignResume_roman_MISS200
                 COMMAND ${CMAKE_COMMAND} -DCOOP_NET=$<TARGET_FILE:coop-net> -DMAP=${RTTR_COOP_S2_DIR}/DATA/MAPS/MISS200.WLD
                         -DLUA=${PROJECT_SOURCE_DIR}/data/RTTR/campaigns/roman/MISS200.lua -DGAME_DIR=${RTTR_COOP_S2_DIR}
                         -DPORT=13727 -DMAX_GF=1500 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/CoopNetCampaignResume_roman_MISS200
                         -DTEST_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/headless/missionComplete.lua
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/checkNetResume.cmake)
        set_tests_properties(CoopNetCampaignResume_roman_MISS200 PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
    endif()
endif()
