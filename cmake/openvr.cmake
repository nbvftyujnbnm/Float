# Fetches the OpenVR SDK header (openvr.h) and its license: headers only.
# Float loads SteamVR's own vrclient at run time, as openvr_api.dll would
# (src/vr.cpp), so no library is linked or shipped.

set(OPENVR_TAG "v2.18.4" CACHE STRING "ValveSoftware/openvr release tag")
set(OPENVR_SHA256 "8a60c7fca0541b5819da9b0ecdbaec9cb99a471887b652b62f034b96746b5fa9"
  CACHE STRING "SHA-256 of headers/openvr.h at OPENVR_TAG (empty = do not check)")
set(OPENVR_LICENSE_SHA256 "f56ff606104d4ef18e617921a75c73ad73b5a1a1d70c69590c29de16919e04ad"
  CACHE STRING "SHA-256 of LICENSE at OPENVR_TAG (empty = do not check)")
set(OPENVR_DIR "" CACHE PATH "Folder that already holds openvr.h and LICENSE. Empty = download.")

function(float_fetch_openvr)
  if(OPENVR_DIR)
    set(_root "${OPENVR_DIR}")
  else()
    set(_root "${CMAKE_BINARY_DIR}/_deps/openvr-${OPENVR_TAG}")
    set(_base "https://raw.githubusercontent.com/ValveSoftware/openvr/${OPENVR_TAG}")
    foreach(_f IN ITEMS "headers/openvr.h|openvr.h|${OPENVR_SHA256}" "LICENSE|LICENSE|${OPENVR_LICENSE_SHA256}")
      string(REPLACE "|" ";" _p "${_f}")
      list(GET _p 0 _src)
      list(GET _p 1 _dst)
      list(LENGTH _p _n)
      set(_hash "")
      if(_n GREATER 2)
        list(GET _p 2 _hash)
      endif()
      if(NOT EXISTS "${_root}/${_dst}")
        message(STATUS "Downloading OpenVR ${OPENVR_TAG} ${_src}")
        if(_hash)
          file(DOWNLOAD "${_base}/${_src}" "${_root}/${_dst}" STATUS _st TLS_VERIFY ON
            EXPECTED_HASH SHA256=${_hash})
        else()
          file(DOWNLOAD "${_base}/${_src}" "${_root}/${_dst}" STATUS _st TLS_VERIFY ON)
        endif()
        list(GET _st 0 _code)
        if(NOT _code EQUAL 0)
          file(REMOVE "${_root}/${_dst}")
          message(FATAL_ERROR "OpenVR download failed: ${_st}\n"
            "Put openvr.h and LICENSE from ${_base} in a folder and pass -DOPENVR_DIR=<folder>,\n"
            "or build without VR: -DFLOAT_VR=OFF.")
        endif()
      endif()
    endforeach()
  endif()
  if(NOT EXISTS "${_root}/openvr.h")
    message(FATAL_ERROR "openvr.h not found under ${_root}")
  endif()
  set(OPENVR_INCLUDE_DIR "${_root}" PARENT_SCOPE)
  set(OPENVR_LICENSE "${_root}/LICENSE" PARENT_SCOPE)
endfunction()
