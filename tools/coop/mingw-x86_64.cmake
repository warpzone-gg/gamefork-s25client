# Windows x64 cross build with MinGW-w64 (posix threads: std::thread/std::mutex need them on GCC 12).
# Dependencies (boost, bzip2, SDL2, SDL2_mixer) live in the prefix built by tools/coop/win-deps.sh.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_SYSTEM_VERSION 10.0.0)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
get_filename_component(_s25coop_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(S25COOP_WIN_PREFIX "${_s25coop_root}/.state/win/prefix" CACHE PATH "MinGW dependency prefix")
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 "${S25COOP_WIN_PREFIX}")
set(CMAKE_PREFIX_PATH "${S25COOP_WIN_PREFIX}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# miniupnpc in the prefix is the static library
set(CMAKE_C_FLAGS_INIT "-DMINIUPNP_STATICLIB")
set(CMAKE_CXX_FLAGS_INIT "-DMINIUPNP_STATICLIB")
