cmake_minimum_required(VERSION 3.16)
project(memedit CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Lua 5.1 is NOT vendored/linked. The game already runs one Lua 5.1 runtime; a
# second embedded copy sharing the game's lua_State corrupts the heap. We use
# only the vendored HEADERS (memedit/lua/include) to compile against the C API
# and leave every lua_* UNDEFINED, resolved at load time from libitbboot.so,
# which re-exports the game's Lua symbols.

file(GLOB MEMEDIT_SRC memedit/*.cpp)

add_library(memedit SHARED ${MEMEDIT_SRC})

target_include_directories(memedit PRIVATE
    memedit
    memedit/lua/include)

# Enable strict warnings
target_compile_options(memedit PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)

# Allow undefined symbols to be resolved at load time from libitbboot.so.
# The game's Lua 5.1 runtime exports lua_* symbols globally.
target_link_options(memedit PRIVATE
    -Wl,--allow-shlib-undefined)

# Output as memedit.so (no lib prefix)
set_target_properties(memedit PROPERTIES
    OUTPUT_NAME memedit
    PREFIX "")
