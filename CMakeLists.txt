cmake_minimum_required(VERSION 3.20)
project(Float VERSION 2.0.0 LANGUAGES CXX RC)  # 2.x: YouTube (1.x: general version, branch general-1.x)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(FLOAT_SELFTEST "Build with --selftest support (CI only)" OFF)
option(FLOAT_VR "SteamVR overlay (x64 only; SteamVR has no ARM64 client)" ON)
option(FLOAT_STATIC_LOADER
  "MSVC: link WebView2LoaderStatic.lib so Float.exe is a single file" ON)

set(WEBVIEW2_VERSION "1.0.4370.26" CACHE STRING "Microsoft.Web.WebView2 NuGet version")
set(WEBVIEW2_SHA256 "1c0dacac84b70109b3fd42f90c53a0ba942abc3a87590d7a4e0ccd86e4a06cf4"
  CACHE STRING "SHA-256 of the .nupkg (empty = do not check)")
set(WEBVIEW2_DIR "" CACHE PATH
  "Extracted WebView2 SDK (folder that contains build/native). Empty = download.")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE MinSizeRel CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# WebView2 SDK (headers + loader only; the runtime itself ships with Windows)
# ---------------------------------------------------------------------------
include(cmake/webview2.cmake)
float_fetch_webview2()   # -> WV2_ROOT, WV2_INCLUDE_DIR, WV2_ARCH, WV2_NATIVE_DIR

set(GEN_DIR ${CMAKE_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${GEN_DIR})
if(NOT MSVC)
  # GCC has no __declspec(uuid); declare the IIDs for __uuidof() instead.
  float_generate_mingw_uuids(${WV2_INCLUDE_DIR}/WebView2.h ${GEN_DIR}/wv2_uuids.h)
  # WebView2.h includes "EventToken.h"; MinGW ships it as eventtoken.h.
  file(WRITE ${GEN_DIR}/EventToken.h "#pragma once\n#include_next <eventtoken.h>\n")
endif()

# What the update check (src/update.cpp) compares releases with: the release
# tag being built (the release workflow passes it), else the newest tag of this
# major version in the build's history ("" if none: every such release is newer).
set(FLOAT_RELEASE_TAG "" CACHE STRING "Release tag being built, e.g. v2.0.0-beta.1 (release workflow)")
set(FLOAT_UPDATE_REPO "nbvftyujnbnm/Float" CACHE STRING "GitHub repository whose releases are offered as updates")
set(FLOAT_BASE_TAG "")
if(FLOAT_RELEASE_TAG)
  if(NOT FLOAT_RELEASE_TAG MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+)(-[0-9A-Za-z.-]+)?$"
     OR NOT CMAKE_MATCH_1 STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR "FLOAT_RELEASE_TAG ${FLOAT_RELEASE_TAG} is not v${PROJECT_VERSION}[-pre]: "
                        "change project(VERSION) in CMakeLists.txt first")
  endif()
  set(FLOAT_BASE_TAG ${FLOAT_RELEASE_TAG})
  string(SUBSTRING ${FLOAT_RELEASE_TAG} 1 -1 FLOAT_VER_LABEL)
  set(FLOAT_FINAL_BUILD 1)
  if(CMAKE_MATCH_2)
    set(FLOAT_FINAL_BUILD 0)
  endif()
else()
  set(FLOAT_VER_LABEL "${PROJECT_VERSION}-dev")
  set(FLOAT_FINAL_BUILD 0)
  find_package(Git QUIET)
  if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --abbrev=7 --match "v${PROJECT_VERSION_MAJOR}.*"
                    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                    OUTPUT_VARIABLE _describe OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rc)
    if(_rc EQUAL 0 AND _describe MATCHES "^v[0-9]")
      # v2.0.0-beta.1-12-g1a2b3c4: 12 commits after the tag v2.0.0-beta.1
      string(REGEX REPLACE "-[0-9]+-g[0-9a-f]+$" "" FLOAT_BASE_TAG "${_describe}")
      string(SUBSTRING ${_describe} 1 -1 _label)
      set(FLOAT_VER_LABEL "${_label}-dev")
    endif()
  endif()
endif()
message(STATUS "Version: ${FLOAT_VER_LABEL} (updates newer than '${FLOAT_BASE_TAG}' from ${FLOAT_UPDATE_REPO})")

file(WRITE ${GEN_DIR}/version.h.tmp
  "#pragma once\n"
  "#define FLOAT_VER_MAJOR ${PROJECT_VERSION_MAJOR}\n"
  "#define FLOAT_VER_MINOR ${PROJECT_VERSION_MINOR}\n"
  "#define FLOAT_VER_PATCH ${PROJECT_VERSION_PATCH}\n"
  "#define FLOAT_VER_TEXT \"${PROJECT_VERSION}\"\n"
  "#define FLOAT_VER_LABEL \"${FLOAT_VER_LABEL}\"\n"
  "#define FLOAT_BASE_TAG \"${FLOAT_BASE_TAG}\"\n"
  "#define FLOAT_FINAL_BUILD ${FLOAT_FINAL_BUILD}\n"
  "#define FLOAT_UPDATE_REPO \"${FLOAT_UPDATE_REPO}\"\n"
  "#define FLOAT_WV2_SDK \"${WEBVIEW2_VERSION}\"\n")
configure_file(${GEN_DIR}/version.h.tmp ${GEN_DIR}/version.h COPYONLY)

# ---------------------------------------------------------------------------
# Float.exe
# ---------------------------------------------------------------------------
add_executable(Float WIN32
  src/main.cpp
  src/window.cpp
  src/browser.cpp
  src/config.cpp
  src/util.cpp
  src/vr.cpp
  src/kanji.cpp
  src/update.cpp
  src/gpustats.cpp
  src/Float.rc)

# SteamVR overlay: Windows.Graphics.Capture + OpenVR, all loaded only when used.
if(FLOAT_VR AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT WV2_ARCH STREQUAL "arm64")
  include(cmake/openvr.cmake)
  float_fetch_openvr()   # -> OPENVR_INCLUDE_DIR, OPENVR_LICENSE
  target_compile_definitions(Float PRIVATE FLOAT_VR=1)
  target_include_directories(Float SYSTEM PRIVATE ${OPENVR_INCLUDE_DIR})
  add_custom_command(TARGET Float POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OPENVR_LICENSE} $<TARGET_FILE_DIR:Float>/OpenVR-LICENSE.txt)
  message(STATUS "SteamVR overlay: on (OpenVR ${OPENVR_TAG} header)")
else()
  message(STATUS "SteamVR overlay: off")
endif()

if(FLOAT_SELFTEST)
  target_sources(Float PRIVATE src/selftest.cpp)
  target_compile_definitions(Float PRIVATE FLOAT_SELFTEST=1)
  target_link_libraries(Float PRIVATE psapi)
endif()

target_include_directories(Float PRIVATE ${GEN_DIR} ${WV2_INCLUDE_DIR} src res)
# Files embedded by Float.rc: rebuild the resources when they change.
set_source_files_properties(src/Float.rc PROPERTIES OBJECT_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/float.js;${CMAKE_CURRENT_SOURCE_DIR}/src/home.html;${CMAKE_CURRENT_SOURCE_DIR}/src/selftest.html;${CMAKE_CURRENT_SOURCE_DIR}/src/Float.manifest;${CMAKE_CURRENT_SOURCE_DIR}/res/Float.ico;${GEN_DIR}/version.h")
target_compile_definitions(Float PRIVATE UNICODE _UNICODE
  "$<$<COMPILE_LANGUAGE:CXX>:WIN32_LEAN_AND_MEAN;NOMINMAX;_WIN32_WINNT=0x0A00;WINVER=0x0A00>")

target_link_libraries(Float PRIVATE
  ole32 oleaut32 user32 gdi32 shell32 shlwapi advapi32 dwmapi uuid version)

if(MSVC)
  set_property(TARGET Float PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no VC++ redist needed
  target_compile_options(Float PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/Zc:__cplusplus;/EHsc>"
    "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<NOT:$<CONFIG:Debug>>>:/O1;/GL;/Gy;/Gw>")
  target_link_options(Float PRIVATE /MANIFEST:NO
    "$<$<NOT:$<CONFIG:Debug>>:/LTCG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>")
  if(FLOAT_STATIC_LOADER)
    target_compile_definitions(Float PRIVATE FLOAT_STATIC_LOADER=1)
    target_link_libraries(Float PRIVATE ${WV2_NATIVE_DIR}/WebView2LoaderStatic.lib)
  endif()
else()
  target_compile_options(Float PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:-municode;-Wall;-Wextra;-Wno-unknown-pragmas;-Wno-missing-field-initializers;-Wno-cast-function-type;-ffunction-sections;-fdata-sections>"
    "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<NOT:$<CONFIG:Debug>>>:-Os>")
  target_link_options(Float PRIVATE -municode -static -Wl,--gc-sections
    "$<$<NOT:$<CONFIG:Debug>>:-s>")
endif()

if(NOT (MSVC AND FLOAT_STATIC_LOADER))
  # Dynamic loader: WebView2Loader.dll has to sit next to Float.exe.
  add_custom_command(TARGET Float POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${WV2_ROOT}/runtimes/win-${WV2_ARCH}/native/WebView2Loader.dll
      $<TARGET_FILE_DIR:Float>/WebView2Loader.dll)
endif()

# License notice that must accompany binary redistributions of the loader.
add_custom_command(TARGET Float POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    ${WV2_ROOT}/LICENSE.txt $<TARGET_FILE_DIR:Float>/WebView2-LICENSE.txt)
