cmake_minimum_required(VERSION 3.24)
# Before project(): afterwards they would do nothing, and the plug-in would need the macOS of the Mac that built it.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
project(STVOX VERSION 0.3.11 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# ST Shell: use a sibling checkout (../st-shell) when present, otherwise fetch
# it. Override with -DST_SHELL_DIR=/path/to/st-shell.
# ---------------------------------------------------------------------------
set(ST_SHELL_DIR "" CACHE PATH "Path to a local st-shell checkout")
set(ST_SHELL_TAG "main" CACHE STRING "st-shell git ref to fetch")

if(ST_SHELL_DIR STREQUAL "" AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../st-shell/CMakeLists.txt")
    set(ST_SHELL_DIR "${CMAKE_CURRENT_LIST_DIR}/../st-shell")
endif()

if(NOT ST_SHELL_DIR STREQUAL "")
    message(STATUS "Using local st-shell at ${ST_SHELL_DIR}")
    add_subdirectory("${ST_SHELL_DIR}" "${CMAKE_BINARY_DIR}/_deps/st-shell-build")
else()
    include(FetchContent)
    FetchContent_Declare(st_shell
        GIT_REPOSITORY https://github.com/davidstokarski/st-shell.git
        GIT_TAG        ${ST_SHELL_TAG}
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(st_shell)
endif()

file(GLOB_RECURSE STVOX_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/Source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Source/*.h")

# An effect that also takes MIDI (the harmony voices can follow a keyboard or a MIDI clip).
st_add_plugin(STVOX
    PRODUCT_NAME    "ST Vox"
    PLUGIN_CODE     Stvx
    VERSION         ${PROJECT_VERSION}
    BUNDLE_SUFFIX   stvox
    NEEDS_MIDI_INPUT
    AU_TYPE         kAudioUnitType_Effect
    VST3_CATEGORIES Fx Dynamics Pitch\ Shift
    SOURCES         ${STVOX_SOURCES})

target_include_directories(STVOX PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Source")

# ---------------------------------------------------------------------------
# Audio Units only get MIDI when they are registered as music effects (aumf), but a music effect can't be inserted on
# an audio track in Logic. So the one AU bundle registers two components that share the same code and state: the normal
# effect (aufx, "ST Vox") and a MIDI-controlled one (aumf, "ST Vox (MIDI)").
# ---------------------------------------------------------------------------
if(APPLE AND TARGET STVOX_AU)
    get_target_property(_vox_plist STVOX_AU MACOSX_BUNDLE_INFO_PLIST)
    file(READ "${_vox_plist}" _vox_xml)
    if(NOT _vox_xml MATCHES "<string>aumf</string>")
        string(REGEX MATCH "<key>AudioComponents</key>[ \t\r\n]*<array>(.*)</array>" _vox_match "${_vox_xml}")
        set(_vox_effect "${CMAKE_MATCH_1}")
        string(FIND "${_vox_effect}" "</array>" _vox_end)
        if(_vox_end GREATER -1)
            string(SUBSTRING "${_vox_effect}" 0 ${_vox_end} _vox_effect)
        endif()
        if(_vox_effect STREQUAL "")
            message(FATAL_ERROR "ST Vox: no AudioComponents entry in ${_vox_plist}")
        endif()
        string(REPLACE "<string>aufx</string>" "<string>aumf</string>" _vox_midi "${_vox_effect}")
        string(REPLACE "ST Vox</string>" "ST Vox (MIDI)</string>" _vox_midi "${_vox_midi}")
        string(REPLACE "${_vox_effect}" "${_vox_effect}${_vox_midi}" _vox_xml "${_vox_xml}")
        file(WRITE "${_vox_plist}" "${_vox_xml}")
    endif()
endif()

option(STVOX_BUILD_TESTS "Build the whole-plugin test tool" OFF)
if(STVOX_BUILD_TESTS)
    add_subdirectory(tests)
endif()
