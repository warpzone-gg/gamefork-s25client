# Copyright (C) 2005 - 2025 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

find_package(BZip2 1.0.6 REQUIRED)
gather_dll(BZIP2)

set(SOURCES_SUBDIRS )
macro(AddDirectory dir)
    file(GLOB SUB_FILES CONFIGURE_DEPENDS ${dir}/*.cpp ${dir}/*.h ${dir}/*.hpp ${dir}/*.tpp)
    set(SOURCES_SUBDIRS ${SOURCES_SUBDIRS} ${SUB_FILES})
    source_group(${dir} FILES ${SUB_FILES})
endmacro()

AddDirectory(addons)
AddDirectory(ai)
AddDirectory(ai/aijh)
AddDirectory(animation)
AddDirectory(buildings)
AddDirectory(controls)
AddDirectory(coop)
AddDirectory(desktops)
AddDirectory(drivers)
AddDirectory(factories)
AddDirectory(figures)
AddDirectory(frontend)
AddDirectory(gameData)
AddDirectory(gameTypes)
AddDirectory(helpers)
AddDirectory(ingameWindows)
AddDirectory(input)
AddDirectory(lua)
AddDirectory(mapGenerator)
AddDirectory(network)
AddDirectory(nodeObjs)
AddDirectory(notifications)
AddDirectory(ogl)
AddDirectory(pathfinding)
AddDirectory(postSystem)
AddDirectory(random)
AddDirectory(resources)
AddDirectory(warpzone)
AddDirectory(world)
file(GLOB SOURCES_OTHER CONFIGURE_DEPENDS *.cpp *.h)
source_group(other FILES ${SOURCES_OTHER})

set(s25Main_SRCS
    ${SOURCES_OTHER}
    ${SOURCES_SUBDIRS}
)

add_library(s25Main STATIC ${s25Main_SRCS})
target_include_directories(s25Main PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(s25Main PROPERTIES CXX_EXTENSIONS OFF)
target_compile_features(s25Main PUBLIC cxx_std_17)

target_link_libraries(s25Main PUBLIC
    siedler2
    lobby_c
    s25util::common
    s25util::network
    mygettext
    s25Common
    rttrConfig
    gamedata
    glad
    driver
    Boost::filesystem Boost::disable_autolinking
    PRIVATE BZip2::BZip2 Boost::iostreams Boost::locale Boost::nowide samplerate_cpp smacker
)

if(WIN32 OR CYGWIN)
    include(CheckIncludeFiles)
    check_include_files("windows.h;dbghelp.h" RTTR_BACKTRACE_HAS_DBGHELP)
else()
    set(RTTR_BACKTRACE_HAS_DBGHELP OFF)
endif()
if(NOT WIN32)
    find_package(Backtrace)
    if(Backtrace_FOUND)
        target_include_directories(s25Main SYSTEM PRIVATE ${Backtrace_INCLUDE_DIRS})
        target_link_libraries(s25Main PRIVATE ${Backtrace_LIBRARIES})
    endif()
    set(RTTR_BACKTRACE_HAS_FUNCTION ${Backtrace_FOUND})
endif()
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/backtrace_config.h.cmake backtrace_config.h @ONLY)
target_include_directories(s25Main PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

# For clock_gettime etc. this is required on some platforms/compilers
find_library(LIBRT rt)
if(LIBRT)
    target_link_libraries(s25Main PUBLIC ${LIBRT})
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(s25Main PUBLIC ${CMAKE_DL_LIBS}) # For dynamic driver loading (DriverWrapper)
endif()


# Warpzone rooms: the pinned static libwarpzone package (lib/libwarpzone.a, include/warpzone.h,
# NATIVE_LIBS.txt) of the Warpzone platform release. Empty: built without Warpzone (the bridge is a no-op).
set(RTTR_WARPZONE_DIR "" CACHE PATH "libwarpzone package directory; empty = without Warpzone rooms")
if(RTTR_WARPZONE_DIR)
    if(NOT EXISTS "${RTTR_WARPZONE_DIR}/include/warpzone.h" OR NOT EXISTS "${RTTR_WARPZONE_DIR}/lib/libwarpzone.a")
        message(FATAL_ERROR "RTTR_WARPZONE_DIR=${RTTR_WARPZONE_DIR} holds no libwarpzone package")
    endif()
    add_library(rttr_warpzone STATIC IMPORTED)
    set_target_properties(rttr_warpzone PROPERTIES IMPORTED_LOCATION "${RTTR_WARPZONE_DIR}/lib/libwarpzone.a"
                                                   INTERFACE_INCLUDE_DIRECTORIES "${RTTR_WARPZONE_DIR}/include")
    file(STRINGS "${RTTR_WARPZONE_DIR}/NATIVE_LIBS.txt" wzNativeLine REGEX "native-static-libs:")
    string(REGEX REPLACE ".*native-static-libs:" "" wzNativeLine "${wzNativeLine}")
    separate_arguments(wzNativeArgs UNIX_COMMAND "${wzNativeLine}")
    # macOS lists "-framework CoreFoundation": keep each pair as one item, else CMake links -lCoreFoundation
    set(wzNativeLibs "")
    set(wzFramework FALSE)
    foreach(arg IN LISTS wzNativeArgs)
        if(wzFramework)
            list(APPEND wzNativeLibs "-framework ${arg}")
            set(wzFramework FALSE)
        elseif(arg STREQUAL "-framework")
            set(wzFramework TRUE)
        else()
            list(APPEND wzNativeLibs "${arg}")
        endif()
    endforeach()
    target_link_libraries(s25Main PUBLIC rttr_warpzone ${wzNativeLibs})
    target_compile_definitions(s25Main PUBLIC RTTR_WITH_WARPZONE)
    message(STATUS "Warpzone rooms: ${RTTR_WARPZONE_DIR}")
endif()

include(EnableWarnings)
enable_warnings(s25Main)
