cmake_minimum_required(VERSION 3.25)
project(ocell LANGUAGES CXX)

option(OCELL_TIME_FORCE_PORTABLE
  "Use std::chrono-based mono_ns on all platforms (no TSC calibration thread)"
  OFF)

# Historical alias for OCELL_TIME_FORCE_PORTABLE.
option(OCELL_FORCE_PORTABLE_TIMER
  "Deprecated alias for OCELL_TIME_FORCE_PORTABLE"
  OFF)

if(OCELL_FORCE_PORTABLE_TIMER AND NOT OCELL_TIME_FORCE_PORTABLE)
  set(OCELL_TIME_FORCE_PORTABLE ON CACHE BOOL
    "Use std::chrono-based mono_ns on all platforms (no TSC calibration thread)"
    FORCE)
  message(STATUS
    "ocell: OCELL_FORCE_PORTABLE_TIMER is deprecated; use OCELL_TIME_FORCE_PORTABLE")
endif()

option(OCELL_BUILD_TESTS "Build ocell tests" OFF)
option(OCELL_BUILD_EXAMPLES "Build ocell examples" OFF)
option(OCELL_BUILD_BENCHES "Build ocell benches" OFF)

add_library(ocell_time SHARED
  src/time/mono.cpp
)
set_target_properties(ocell_time PROPERTIES
  OUTPUT_NAME ocell
  EXPORT_NAME time
)
add_library(ocell::time ALIAS ocell_time)

# Header-only work contracts + signal-tree / linear schedulers (optional domain).
add_library(ocell_exec INTERFACE)
target_include_directories(ocell_exec
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
set_target_properties(ocell_exec PROPERTIES EXPORT_NAME exec)
add_library(ocell::exec ALIAS ocell_exec)

# Header-only concurrent primitives (optional domain).
add_library(ocell_sync INTERFACE)
target_include_directories(ocell_sync
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
set_target_properties(ocell_sync PROPERTIES EXPORT_NAME sync)
add_library(ocell::sync ALIAS ocell_sync)

# Curated default set (currently just time — exec/sync are opt-in).
add_library(ocell INTERFACE)
target_link_libraries(ocell INTERFACE ocell_time)
add_library(ocell::ocell ALIAS ocell)

target_include_directories(ocell_time
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_compile_definitions(ocell_time
  PUBLIC
    $<$<BOOL:${OCELL_TIME_FORCE_PORTABLE}>:OCELL_TIME_FORCE_PORTABLE=1>
    $<$<BOOL:${OCELL_TIME_FORCE_PORTABLE}>:OCELL_FORCE_PORTABLE_TIMER=1>
)

set_property(TARGET ocell_time PROPERTY CXX_EXTENSIONS OFF)

# C++26: prefer explicit compiler flags (CMake/GCC pairs often lag behind `-std=c++26`
# / `-std=c++2c`), then fall back to `cxx_std_26` when the generator knows how to map it.
include(CheckCXXCompilerFlag)
set(_ocell_cxx26_applied FALSE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|IntelLLVM")
  check_cxx_compiler_flag("-std=c++26" _ocell_std_cpp26)
  if(_ocell_std_cpp26)
    target_compile_options(ocell_time PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=c++26>)
    set(_ocell_cxx26_applied TRUE)
  else()
    check_cxx_compiler_flag("-std=c++2c" _ocell_std_cpp2c)
    if(_ocell_std_cpp2c)
      target_compile_options(ocell_time PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=c++2c>)
      set(_ocell_cxx26_applied TRUE)
    endif()
  endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  check_cxx_compiler_flag("/std:c++26" _ocell_msvc_std26)
  if(_ocell_msvc_std26)
    target_compile_options(ocell_time PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++26>)
    set(_ocell_cxx26_applied TRUE)
  else()
    check_cxx_compiler_flag("/std:c++latest" _ocell_msvc_latest)
    if(_ocell_msvc_latest)
      target_compile_options(ocell_time PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++latest>)
      set(_ocell_cxx26_applied TRUE)
    endif()
  endif()
endif()

if(NOT _ocell_cxx26_applied AND CMAKE_CXX_COMPILE_FEATURES
    AND "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
  target_compile_features(ocell_time PUBLIC cxx_std_26)
  set(_ocell_cxx26_applied TRUE)
endif()

if(NOT _ocell_cxx26_applied)
  message(FATAL_ERROR
    "ocell requires C++26, but no working mode was found for ${CMAKE_CXX_COMPILER_ID} "
    "${CMAKE_CXX_COMPILER_VERSION}. Try GCC 14+, Clang 17+, or MSVC with /std:c++26 or "
    "/std:c++latest, or upgrade CMake if your toolchain supports C++26 via cxx_std_26.")
endif()

if(OCELL_TIME_FORCE_PORTABLE)
  message(STATUS "ocell: portable high_resolution_clock timer (OCELL_TIME_FORCE_PORTABLE=ON)")
elseif(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86|X86|x86)$")
  message(STATUS
    "ocell: ${CMAKE_SYSTEM_PROCESSOR} — using portable timer (no TSC); "
    "set OCELL_TIME_FORCE_PORTABLE=ON to silence arch-specific logic in packaging.")
endif()

include(GNUInstallDirs)

install(TARGETS ocell_time ocell_exec ocell_sync ocell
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

# ── tests / examples ────────────────────────────────────────────────────────

function(ocell_apply_cxx26 target_name)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|IntelLLVM")
    if(_ocell_std_cpp26)
      target_compile_options(${target_name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=c++26>)
    elseif(_ocell_std_cpp2c)
      target_compile_options(${target_name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=c++2c>)
    endif()
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    if(_ocell_msvc_std26)
      target_compile_options(${target_name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++26>)
    elseif(_ocell_msvc_latest)
      target_compile_options(${target_name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++latest>)
    endif()
  endif()
endfunction()

if(OCELL_BUILD_TESTS)
  find_package(Threads REQUIRED)
  add_executable(ocell_exec_test_scheduler tests/exec/test_scheduler.cpp)
  target_link_libraries(ocell_exec_test_scheduler PRIVATE ocell::exec Threads::Threads)
  ocell_apply_cxx26(ocell_exec_test_scheduler)

  add_executable(ocell_sync_test_bounded_queue tests/sync/test_bounded_queue.cpp)
  target_link_libraries(ocell_sync_test_bounded_queue PRIVATE ocell::sync Threads::Threads)
  ocell_apply_cxx26(ocell_sync_test_bounded_queue)

  add_executable(ocell_sync_test_spmc_byte_queue tests/sync/test_spmc_byte_queue.cpp)
  target_link_libraries(ocell_sync_test_spmc_byte_queue PRIVATE ocell::sync)
  ocell_apply_cxx26(ocell_sync_test_spmc_byte_queue)

  add_executable(ocell_sync_test_spsc_ring tests/sync/test_spsc_ring.cpp)
  target_link_libraries(ocell_sync_test_spsc_ring PRIVATE ocell::sync Threads::Threads)
  ocell_apply_cxx26(ocell_sync_test_spsc_ring)

  add_executable(ocell_sync_test_spmc_shm tests/sync/test_spmc_shm.cpp)
  target_link_libraries(ocell_sync_test_spmc_shm PRIVATE ocell::sync)
  ocell_apply_cxx26(ocell_sync_test_spmc_shm)
endif()

if(OCELL_BUILD_EXAMPLES)
  find_package(Threads REQUIRED)

  add_executable(ocell_time_example_basic examples/time/basic.cpp)
  target_link_libraries(ocell_time_example_basic PRIVATE ocell::time Threads::Threads)
  ocell_apply_cxx26(ocell_time_example_basic)

  add_executable(ocell_exec_example_basic examples/exec/basic.cpp)
  target_link_libraries(ocell_exec_example_basic PRIVATE ocell::exec)
  ocell_apply_cxx26(ocell_exec_example_basic)

  add_executable(ocell_sync_example_basic examples/sync/basic.cpp)
  target_link_libraries(ocell_sync_example_basic PRIVATE ocell::sync Threads::Threads)
  ocell_apply_cxx26(ocell_sync_example_basic)

  add_executable(ocell_sync_example_fanout examples/sync/fanout.cpp)
  target_link_libraries(ocell_sync_example_fanout PRIVATE ocell::sync ocell::time)
  ocell_apply_cxx26(ocell_sync_example_fanout)
endif()

if(OCELL_BUILD_BENCHES)
  find_package(Threads REQUIRED)
  add_executable(ocell_sync_bench_bounded_queue benches/sync/bench_bounded_queue.cpp)
  target_link_libraries(ocell_sync_bench_bounded_queue PRIVATE ocell::sync ocell::time Threads::Threads)
  ocell_apply_cxx26(ocell_sync_bench_bounded_queue)

  add_executable(ocell_sync_bench_spmc_byte_queue benches/sync/bench_spmc_byte_queue.cpp)
  target_link_libraries(ocell_sync_bench_spmc_byte_queue PRIVATE ocell::sync ocell::time)
  ocell_apply_cxx26(ocell_sync_bench_spmc_byte_queue)
endif()
