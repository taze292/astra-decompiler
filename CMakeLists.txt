cmake_minimum_required(VERSION 3.20)
project(AstraDecompiler VERSION 0.7.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/luau/Common/include/Luau/Bytecode.h")
    set(ASTRA_DEFAULT_LUAU "${CMAKE_CURRENT_SOURCE_DIR}/luau")
else()
    set(ASTRA_DEFAULT_LUAU "${CMAKE_CURRENT_SOURCE_DIR}/luau-master/luau-master")
endif()
# The decompiler itself does not use Luau sources (see src/bytecode/Spec.hpp).
# Only the compiler/VM tests and corpus tools need a checkout, of any release.
set(ASTRA_LUAU_DIR "${ASTRA_DEFAULT_LUAU}" CACHE PATH "Local, untracked Luau source checkout (tests and tools only)")
if(EXISTS "${ASTRA_LUAU_DIR}/Common/include/Luau/Bytecode.h")
    set(ASTRA_HAVE_LUAU ON)
else()
    set(ASTRA_HAVE_LUAU OFF)
endif()

set(ASTRA_INTERNAL_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/bytecode"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/analysis"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/reconstruction")

add_library(AstraDecompiler
    src/api/Decompiler.cpp
    src/api/Options.cpp
    src/api/Batch.cpp
    src/bytecode/Bytecode.cpp
    src/analysis/ControlFlow.cpp
    src/analysis/Exports.cpp
    src/reconstruction/Analysis.cpp
    src/reconstruction/Expressions.cpp
    src/reconstruction/Format.cpp
    src/reconstruction/Lowering.cpp
    src/reconstruction/Optimize.cpp
    src/reconstruction/Predicates.cpp
    src/reconstruction/Render.cpp
    src/reconstruction/Structure.cpp
    src/reconstruction/Symbols.cpp)
target_include_directories(AstraDecompiler
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE ${ASTRA_INTERNAL_INCLUDE_DIRS})
if(MSVC)
    target_compile_options(AstraDecompiler PRIVATE /W4 /EHsc)
else()
    target_compile_options(AstraDecompiler PRIVATE -Wall -Wextra -Wpedantic)
endif()

find_package(Threads REQUIRED)
target_link_libraries(AstraDecompiler PRIVATE Threads::Threads)

add_executable(astra
    src/cli/Main.cpp
    src/cli/WebSocketServer.cpp
    src/cli/BatchFiles.cpp
    src/cli/Tray.cpp)
target_link_libraries(astra PRIVATE AstraDecompiler)
target_compile_definitions(astra PRIVATE ASTRA_VERSION="${PROJECT_VERSION}")
if(WIN32)
    # Icon (regenerate with dev/tools/MakeIcon.ps1) and Explorer version details.
    set(ASTRA_RESOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/cli/resources")
    configure_file("${ASTRA_RESOURCE_DIR}/Astra.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/Astra.rc" @ONLY)
    target_sources(astra PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Astra.rc")
    target_link_libraries(astra PRIVATE ws2_32 bcrypt user32 shell32)
endif()

include(cmake/DeveloperTools.cmake)
include(cmake/Tests.cmake)
