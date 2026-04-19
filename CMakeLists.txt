cmake_minimum_required(VERSION 3.25)
project(ocell LANGUAGES CXX)

option(OCELL_FORCE_PORTABLE_TIMER
  "Use std::chrono-based NanoTime on all platforms (no TSC calibration thread)"
  OFF)

add_library(ocell SHARED
  src/ocell.cpp
)

target_include_directories(ocell
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_compile_definitions(ocell
  PUBLIC
    $<$<BOOL:${OCELL_FORCE_PORTABLE_TIMER}>:OCELL_FORCE_PORTABLE_TIMER=1>
)

set_property(TARGET ocell PROPERTY CXX_EXTENSIONS OFF)

# C++26: prefer explicit compiler flags (CMake/GCC pairs often lag behind `-std=c++26`
# / `-std=c++2c`), then fall back to `cxx_std_26` when the generator knows how to map it.
include(CheckCXXCompilerFlag)
set(_ocell_cxx26_applied FALSE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|IntelLLVM")
  check_cxx_compiler_flag("-std=c++26" _ocell_std_cpp26)
  if(_ocell_std_cpp26)
    target_compile_options(ocell PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=c++26>)
    set(_ocell_cxx26_applied TRUE)
  else()
    check_cxx_compiler_flag("-std=c++2c" _ocell_std_cpp2c)
    if(_ocell_std_cpp2c)
      target_compile_options(ocell PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=c++2c>)
      set(_ocell_cxx26_applied TRUE)
    endif()
  endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  check_cxx_compiler_flag("/std:c++26" _ocell_msvc_std26)
  if(_ocell_msvc_std26)
    target_compile_options(ocell PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++26>)
    set(_ocell_cxx26_applied TRUE)
  else()
    check_cxx_compiler_flag("/std:c++latest" _ocell_msvc_latest)
    if(_ocell_msvc_latest)
      target_compile_options(ocell PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++latest>)
      set(_ocell_cxx26_applied TRUE)
    endif()
  endif()
endif()

if(NOT _ocell_cxx26_applied AND CMAKE_CXX_COMPILE_FEATURES
    AND "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
  target_compile_features(ocell PUBLIC cxx_std_26)
  set(_ocell_cxx26_applied TRUE)
endif()

if(NOT _ocell_cxx26_applied)
  message(FATAL_ERROR
    "ocell requires C++26, but no working mode was found for ${CMAKE_CXX_COMPILER_ID} "
    "${CMAKE_CXX_COMPILER_VERSION}. Try GCC 14+, Clang 17+, or MSVC with /std:c++26 or "
    "/std:c++latest, or upgrade CMake if your toolchain supports C++26 via cxx_std_26.")
endif()

if(OCELL_FORCE_PORTABLE_TIMER)
  message(STATUS "ocell: portable high_resolution_clock timer (OCELL_FORCE_PORTABLE_TIMER=ON)")
elseif(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86|X86|x86)$")
  message(STATUS
    "ocell: ${CMAKE_SYSTEM_PROCESSOR} — using portable timer (no TSC); "
    "set OCELL_FORCE_PORTABLE_TIMER=ON to silence arch-specific logic in packaging.")
endif()

include(GNUInstallDirs)

install(TARGETS ocell
  EXPORT ocellTargets
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/ocell"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

install(EXPORT ocellTargets
  FILE ocellTargets.cmake
  NAMESPACE ocell::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/ocell")
