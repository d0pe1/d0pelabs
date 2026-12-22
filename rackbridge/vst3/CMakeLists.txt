# rackbridge VST3 plug-ins (Receive + Send in one bundle), the SDK validator, and
# the offline test tools. SPDX-License-Identifier: GPL-3.0-or-later
#
# MSYS2 MINGW64, from the repo root:
#   cmake -S vst3 -B build/vst3 -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/vst3 --target rackbridge rbvst3host rbprobe
# The bundle lands in build/vst3/VST3/Release/rackbridge.vst3 and the validator
# runs on it after every build. Nothing is installed or linked into a system folder.

cmake_minimum_required(VERSION 3.25.0)

# SDK options: no VSTGUI (the editor is plain Win32, source/rbvst_editor.cpp), no SDK examples, and never a
# symlink into C:\Program Files\Common Files\VST3.
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES ON CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
set(SMTG_RUN_VST_VALIDATOR ON CACHE BOOL "" FORCE)
set(SMTG_CREATE_MODULE_INFO ON CACHE BOOL "" FORCE)

set(RB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(vst3sdk_SOURCE_DIR "${RB_ROOT}/third_party/vst3sdk")

project(rackbridge-vst3
    VERSION 2.1.1
    DESCRIPTION "rackbridge Send / Receive VST3 plug-ins"
)

add_subdirectory(${vst3sdk_SOURCE_DIR} ${PROJECT_BINARY_DIR}/vst3sdk EXCLUDE_FROM_ALL)
smtg_enable_vst3_sdk()

# Self-contained binaries: no libstdc++/libgcc/winpthread DLLs next to the host.
if(MINGW)
    # MinGW's libstdc++ has no std::aligned_alloc, which the SDK's IDataExchange
    # helper needs. The plug-ins do not use it, so it is left out of `sdk`.
    get_target_property(_sdk_sources sdk SOURCES)
    list(FILTER _sdk_sources EXCLUDE REGEX "vst/utility/dataexchange\\.cpp$")
    set_target_properties(sdk PROPERTIES SOURCES "${_sdk_sources}")
    set(RB_STATIC_LINK -static -static-libgcc -static-libstdc++)
    foreach(t validator moduleinfotool)
        if(TARGET ${t})
            target_link_options(${t} PRIVATE ${RB_STATIC_LINK})
        endif()
    endforeach()
    # The validator's Windows entry point is wmain.
    target_link_options(validator PRIVATE -municode)
endif()

smtg_add_vst3plugin(rackbridge
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/vstsinglecomponenteffect.h
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/common/pluginview.cpp
    source/rbvst_common.h
    source/rbvst_editor.cpp
    source/rbvst_editor.h
    source/rbvst_ids.h
    source/rbvst_io.cpp
    source/rbvst_io.h
    source/rbvst_midi.cpp
    source/rbvst_midi.h
    source/rbvst_receive.cpp
    source/rbvst_receive.h
    source/rbvst_send.cpp
    source/rbvst_send.h
    source/rbvst_entry.cpp
)
target_compile_features(rackbridge PUBLIC cxx_std_17)
target_include_directories(rackbridge PRIVATE ${RB_ROOT}/core/include)
target_link_libraries(rackbridge PRIVATE sdk)
if(MINGW)
    target_link_options(rackbridge PRIVATE ${RB_STATIC_LINK})
    target_link_libraries(rackbridge PRIVATE advapi32 comctl32 gdi32 user32)
endif()

# Measurement only (own bundle, never part of rackbridge.vst3): where does the host
# put MIDI events inside a block? See source/rbvst_timingprobe.cpp.
smtg_add_vst3plugin(rackbridge-probe
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/vstsinglecomponenteffect.h
    source/rbvst_timingprobe.cpp
)
target_compile_features(rackbridge-probe PUBLIC cxx_std_17)
target_link_libraries(rackbridge-probe PRIVATE sdk)
if(MINGW)
    target_link_options(rackbridge-probe PRIVATE ${RB_STATIC_LINK})
endif()

# --- test tools (sources in tools/) -------------------------------------------

add_executable(rbprobe EXCLUDE_FROM_ALL ${RB_ROOT}/tools/rbprobe.cpp)
target_compile_features(rbprobe PRIVATE cxx_std_17)
target_include_directories(rbprobe PRIVATE ${RB_ROOT}/core/include)
if(WIN32)
    target_link_libraries(rbprobe PRIVATE advapi32 winmm)
endif()

add_executable(rbvst3host EXCLUDE_FROM_ALL
    ${RB_ROOT}/tools/rbvst3host.cpp
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/plugprovider.cpp
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/common/memorystream.cpp
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/module_win32.cpp
)
target_compile_features(rbvst3host PRIVATE cxx_std_17)
target_include_directories(rbvst3host PRIVATE ${RB_ROOT}/core/include)
target_link_libraries(rbvst3host PRIVATE sdk_hosting)
if(MINGW)
    target_link_options(rbvst3host PRIVATE ${RB_STATIC_LINK})
    target_link_options(rbprobe PRIVATE ${RB_STATIC_LINK})
    target_link_libraries(rbvst3host PRIVATE advapi32 winmm ole32 shell32)
endif()
