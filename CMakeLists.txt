cmake_minimum_required(VERSION 3.21)
project(LibreSpatial LANGUAGES CXX VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  add_compile_options(/W4 /permissive- /Zc:__cplusplus)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(oscore STATIC
  core/src/biquad.cpp
  core/src/fft.cpp
  core/src/convolution.cpp
  core/src/oshr.cpp
)
target_include_directories(oscore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core/include)

include(CTest)
if(BUILD_TESTING)
  add_executable(os_tests tests/test_main.cpp)
  target_link_libraries(os_tests PRIVATE oscore)
  add_test(NAME os_unit COMMAND os_tests)

  add_executable(null_harness harness/null_harness.cpp)
  target_link_libraries(null_harness PRIVATE oscore)
  add_test(NAME os_null_harness COMMAND null_harness)

  # Offline cover for the endpoint installer's helpers (no elevation, no registry writes).
  if(WIN32)
    # Windows PowerShell 5.1 started from PowerShell 7 (the CI step shell) inherits its
    # PSModulePath and loads the 7.x security module, whose type data collides with 5.1's
    # ("member ... is already present") on the first Get-Acl. Unset it so 5.1 rebuilds its own.
    add_test(NAME os_installer_check
             COMMAND ${CMAKE_COMMAND} -E env --unset=PSModulePath
                     powershell -NoProfile -ExecutionPolicy Bypass
                     -File ${CMAKE_CURRENT_SOURCE_DIR}/tests/installer_check.ps1
                     ${CMAKE_CURRENT_SOURCE_DIR}/installer/Install.ps1)
  endif()
endif()

# The APO itself needs the WDK headers (audioenginebaseapo.h) and a signed driver package to
# ship, so it is opt-in: everything above builds with MSVC alone.
option(BUILD_APO "Build the Windows APO shell (requires the Windows Driver Kit)" OFF)
if(BUILD_APO)
  if(NOT MSVC)
    message(FATAL_ERROR "BUILD_APO requires MSVC: the APO headers are Windows-only.")
  endif()

  file(GLOB WDK_APO_HEADERS
    "C:/Program Files (x86)/Windows Kits/10/Include/*/km/audioenginebaseapo.h"
    "C:/Program Files (x86)/Windows Kits/10/Include/*/shared/audioenginebaseapo.h"
    "C:/Program Files (x86)/Windows Kits/10/Include/*/um/audioenginebaseapo.h")
  if(NOT WDK_APO_HEADERS)
    message(FATAL_ERROR
      "BUILD_APO=ON but audioenginebaseapo.h was not found under "
      "'C:/Program Files (x86)/Windows Kits/10/Include'. Install the Windows Driver Kit "
      "(Visual Studio Installer -> Individual components -> Windows Driver Kit) or build "
      "without -DBUILD_APO to get the core, tests and harness only.")
  endif()
  list(SORT WDK_APO_HEADERS)
  list(REVERSE WDK_APO_HEADERS)
  list(GET WDK_APO_HEADERS 0 WDK_APO_HEADER)
  get_filename_component(WDK_APO_KM_DIR "${WDK_APO_HEADER}" DIRECTORY)
  get_filename_component(WDK_APO_VER_DIR "${WDK_APO_KM_DIR}" DIRECTORY)   # .../Include/<ver>
  get_filename_component(WDK_APO_INC_ROOT "${WDK_APO_VER_DIR}" DIRECTORY) # .../Include

  add_library(osapo_core STATIC apo/src/chain_parse.cpp apo/src/apo_log.cpp)
  target_include_directories(osapo_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/apo/include
    ${CMAKE_CURRENT_SOURCE_DIR}/core/include)
  target_compile_definitions(osapo_core PUBLIC _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
  target_link_libraries(osapo_core PUBLIC shell32 ole32)  # SHGetKnownFolderPath, CoTaskMemFree

  # The shipped binary never reads the test hooks; these variants are built with
  # LIBRESPATIAL_TEST_HOOKS so the chain tests can still aim it at the mock (review R46).
  add_library(osapo_core_test STATIC apo/src/chain_parse.cpp apo/src/apo_log.cpp)
  target_include_directories(osapo_core_test PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/apo/include
    ${CMAKE_CURRENT_SOURCE_DIR}/core/include)
  target_compile_definitions(osapo_core_test PUBLIC _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
  target_compile_definitions(osapo_core_test PRIVATE LIBRESPATIAL_TEST_HOOKS)
  target_link_libraries(osapo_core_test PUBLIC shell32 ole32)

  add_library(osapo SHARED apo/src/chain_apo.cpp apo/src/child_chain.cpp apo/src/dllmain.cpp
                            apo/apo.def)
  set_target_properties(osapo PROPERTIES OUTPUT_NAME "LibreSpatialApo" PREFIX "")
  target_include_directories(osapo PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/apo/include
    ${CMAKE_CURRENT_SOURCE_DIR}/core/include
    ${WDK_APO_KM_DIR}
    ${WDK_APO_INC_ROOT}/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/shared
    ${WDK_APO_INC_ROOT}/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/ucrt)
  target_link_libraries(osapo PRIVATE osapo_core oscore ole32 audiobaseprocessingobject legacy_stdio_definitions)  # RegisterAPO/UnregisterAPO
  target_compile_definitions(osapo PRIVATE _WIN32_WINNT=0x0A00 UNICODE _UNICODE)

  add_library(osapo_test SHARED apo/src/chain_apo.cpp apo/src/child_chain.cpp apo/src/dllmain.cpp
                            apo/apo.def)
  # Same output name as the shipped DLL (its .def names it) in its own folder: both variants then
  # build in one tree, and the linker does not warn about a renamed binary.
  set_target_properties(osapo_test PROPERTIES
    OUTPUT_NAME "LibreSpatialApo"
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test")
  target_include_directories(osapo_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/apo/include
    ${CMAKE_CURRENT_SOURCE_DIR}/core/include
    ${WDK_APO_KM_DIR}
    ${WDK_APO_INC_ROOT}/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/shared
    ${WDK_APO_INC_ROOT}/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/ucrt)
  target_link_libraries(osapo_test PRIVATE osapo_core_test oscore ole32 audiobaseprocessingobject legacy_stdio_definitions)
  target_compile_definitions(osapo_test PRIVATE _WIN32_WINNT=0x0A00 UNICODE _UNICODE LIBRESPATIAL_TEST_HOOKS)

  # Activation smoke test: runs without registering anything (see tests/apo_smoke.cpp).
  add_executable(os_apo_smoke tests/apo_smoke.cpp)
  target_include_directories(os_apo_smoke PRIVATE ${WDK_APO_KM_DIR})
  target_link_libraries(os_apo_smoke PRIVATE ole32)
  add_dependencies(os_apo_smoke osapo)
  add_test(NAME os_apo_smoke COMMAND os_apo_smoke $<TARGET_FILE:osapo>)

  # Chain cover without audiodg: a deterministic mock child stands in for the displaced effect.
  add_executable(os_chain_unit tests/chain_unit.cpp)
  target_link_libraries(os_chain_unit PRIVATE osapo_core)
  add_test(NAME os_chain_unit COMMAND os_chain_unit)

  add_library(MockChildApo SHARED tests/mock_child_apo.cpp tests/mock_child.def)
  set_target_properties(MockChildApo PROPERTIES PREFIX "")
  target_include_directories(MockChildApo PRIVATE ${WDK_APO_KM_DIR})
  target_link_libraries(MockChildApo PRIVATE ole32)

  add_executable(os_chain_host tests/chain_host.cpp)
  target_include_directories(os_chain_host PRIVATE ${WDK_APO_KM_DIR})
  target_link_libraries(os_chain_host PRIVATE ole32)
  add_dependencies(os_chain_host osapo_test MockChildApo)
  add_test(NAME os_chain_host COMMAND os_chain_host $<TARGET_FILE:osapo_test> $<TARGET_FILE:MockChildApo>
           "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/chain-marker.txt")

  # The aggregation contract audiodg relies on, plus the engine's call order between Initialize and
  # LockForProcess - the window the live run died in. The fake outer counts only its own
  # references, so an AddRef that lands on the inner object instead is visible as a missing one.
  add_executable(os_aggregation tests/aggregation.cpp)
  target_include_directories(os_aggregation PRIVATE ${WDK_APO_KM_DIR})
  target_link_libraries(os_aggregation PRIVATE ole32)
  add_dependencies(os_aggregation osapo_test MockChildApo)
  add_test(NAME os_aggregation COMMAND os_aggregation $<TARGET_FILE:osapo_test> $<TARGET_FILE:MockChildApo>
           "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}")

  # The paths the chain host cannot reach: a call before the engine locks the APO, and a call
  # with no child effect (review A24).
  add_executable(os_chain_edge tests/chain_edge.cpp)
  target_include_directories(os_chain_edge PRIVATE ${WDK_APO_KM_DIR})
  target_link_libraries(os_chain_edge PRIVATE ole32)
  add_dependencies(os_chain_edge osapo_test MockChildApo)
  add_test(NAME os_chain_edge COMMAND os_chain_edge $<TARGET_FILE:osapo_test> $<TARGET_FILE:MockChildApo>
           "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/edge-marker.txt" edge)
  add_test(NAME os_chain_flags COMMAND os_chain_edge $<TARGET_FILE:osapo_test> $<TARGET_FILE:MockChildApo>
           "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/flags-marker.txt" flags)
  add_test(NAME os_chain_inplace COMMAND os_chain_edge $<TARGET_FILE:osapo_test> $<TARGET_FILE:MockChildApo>
           "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/inplace-marker.txt" inplace)

  # The shipped DLL must ignore the environment hooks the tests use (review R46). The guard runs
  # the same sequence twice: once against the test DLL, which has to honour them, and once against
  # the shipped DLL, which has to ignore them.
  add_executable(os_hook_guard tests/hook_guard.cpp)
  target_include_directories(os_hook_guard PRIVATE ${WDK_APO_KM_DIR})
  target_link_libraries(os_hook_guard PRIVATE ole32)
  add_dependencies(os_hook_guard osapo osapo_test MockChildApo)
  add_test(NAME os_hook_guard COMMAND os_hook_guard $<TARGET_FILE:osapo> $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/hook-guard")

  # Keep test log lines out of %ProgramData%\LibreSpatial\logs\apo.log: the live check greps that
  # file, and a test's "child lock ok" there would read as live evidence.
  file(TO_NATIVE_PATH "${CMAKE_CURRENT_BINARY_DIR}/test-logs" OS_TEST_LOG_DIR)
  # The smoke test loads the shipped DLL, where R46 removed the log-dir hook: point ProgramData
  # at the build tree so its lines never reach %ProgramData%\LibreSpatial\logs\apo.log, the
  # file the live check greps (review D-WP9-1).
  set(OS_TEST_PROGRAMDATA "${CMAKE_CURRENT_BINARY_DIR}/test-programdata")
  file(MAKE_DIRECTORY "${OS_TEST_PROGRAMDATA}/LibreSpatial/logs")
  set_tests_properties(os_apo_smoke os_chain_host os_chain_edge os_chain_flags os_chain_inplace
                       os_aggregation PROPERTIES
                       ENVIRONMENT "LIBRESPATIAL_LOG_DIR=${OS_TEST_LOG_DIR};ProgramData=${OS_TEST_PROGRAMDATA}")

  # Live evidence harness for step 1e: needs a real endpoint, so it is built but not a test.
  add_executable(os_loopback harness/loopback_check.cpp)
  target_link_libraries(os_loopback PRIVATE ole32)

  message(STATUS "APO shell enabled, WDK headers from ${WDK_APO_KM_DIR}")
endif()

# WP12 step b: mono/stereo -> virtual 7.1 upmixer (appended; nothing above changes).
target_sources(oscore PRIVATE core/src/upmix.cpp)
if(BUILD_TESTING)
  add_executable(os_m2_upmix tests/m2_upmix.cpp)
  target_link_libraries(os_m2_upmix PRIVATE oscore)
  add_test(NAME os_m2_upmix COMMAND os_m2_upmix)
endif()

# WP12 - M2 binaural engine, appended block: no existing target above is touched.
if(BUILD_TESTING)
  add_executable(os_m2_layout tests/m2_layout.cpp)
  target_link_libraries(os_m2_layout PRIVATE oscore)
  add_test(NAME os_m2_layout COMMAND os_m2_layout)
endif()

# WP12 step c: binaural renderer (appended; nothing above changes).
target_sources(oscore PRIVATE core/src/binaural.cpp)
if(BUILD_TESTING)
  add_executable(os_m2_binaural tests/m2_binaural.cpp)
  target_link_libraries(os_m2_binaural PRIVATE oscore)
  add_test(NAME os_m2_binaural COMMAND os_m2_binaural)
endif()

# WP12 step d: look-ahead true-peak limiter (appended; nothing above changes).
target_sources(oscore PRIVATE core/src/limiter.cpp)
if(BUILD_TESTING)
  add_executable(os_m2_limiter tests/m2_limiter.cpp)
  target_link_libraries(os_m2_limiter PRIVATE oscore)
  add_test(NAME os_m2_limiter COMMAND os_m2_limiter)
endif()

# WP12 step e: the processing chain object (appended; nothing above changes).
target_sources(oscore PRIVATE core/src/chain.cpp)
if(BUILD_TESTING)
  add_executable(os_m2_chain tests/m2_chain.cpp)
  target_link_libraries(os_m2_chain PRIVATE oscore)
  add_test(NAME os_m2_chain COMMAND os_m2_chain)
endif()

# WP13 steps a and c: the re-blocking adapter and the built-in procedural HRIR set (appended;
# nothing above changes). The checks are written first, so this block alone does not build yet.
if(BUILD_TESTING)
  add_executable(os_m2_adapter tests/m2_adapter.cpp)
  target_include_directories(os_m2_adapter PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/apo/include")
  target_link_libraries(os_m2_adapter PRIVATE oscore)
  add_test(NAME os_m2_adapter COMMAND os_m2_adapter)

  find_program(OS_PYTHON_EXE NAMES python python3)
  if(NOT OS_PYTHON_EXE)
    message(FATAL_ERROR "the procedural HRIR test needs python to run tools/hrtf-convert.py")
  endif()
  add_executable(os_m2_procedural tests/m2_procedural.cpp)
  target_link_libraries(os_m2_procedural PRIVATE oscore)
  add_test(NAME os_m2_procedural COMMAND os_m2_procedural
           "${OS_PYTHON_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/hrtf-convert.py"
           "${CMAKE_CURRENT_BINARY_DIR}/procedural-emit.oshr")
endif()

# WP13 step c: the built-in procedural set the ladder falls back to (appended; nothing above
# changes).
target_sources(oscore PRIVATE core/src/procedural.cpp)

# WP13 steps a, b, d and e: the chain inside the APO, offline (appended). The test build carries
# the allocation counter and the bypass switch; the shipped DLL is built without either.
if(BUILD_APO AND BUILD_TESTING)
  target_sources(osapo_test PRIVATE apo/src/test_hooks.cpp)

  add_executable(os_chain_spatial tests/chain_spatial.cpp)
  target_include_directories(os_chain_spatial PRIVATE ${WDK_APO_KM_DIR})
  # oscore: the file mode writes its set fixture with the container's own writer.
  target_link_libraries(os_chain_spatial PRIVATE ole32 oscore)
  add_dependencies(os_chain_spatial osapo_test MockChildApo)
  add_test(NAME os_chain_spatial COMMAND os_chain_spatial $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/spatial-marker.txt"
           "${CMAKE_CURRENT_BINARY_DIR}/spatial-logs" engaged)
  # No child at all: the ladder, the bit-exact bypass and the failed relock.
  add_test(NAME os_chain_spatial_fallback COMMAND os_chain_spatial $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/spatial-fallback-marker.txt"
           "${CMAKE_CURRENT_BINARY_DIR}/spatial-fallback-logs" fallback)
  # A readable, valid set at the stream rate: the stage must load it and log "set file".
  add_test(NAME os_chain_spatial_file COMMAND os_chain_spatial $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/spatial-file-marker.txt"
           "${CMAKE_CURRENT_BINARY_DIR}/spatial-file-logs" file)

  # The same sequences with the local stage engaged: the displaced effect still runs after our
  # stage, and the historical identity expectations still hold with the stage bypassed.
  add_test(NAME os_chain_host_engaged COMMAND os_chain_host $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/chain-marker-engaged.txt" engaged)
  add_test(NAME os_chain_edge_engaged COMMAND os_chain_edge $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/edge-marker-engaged.txt" edge engaged)
  add_test(NAME os_chain_flags_engaged COMMAND os_chain_edge $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/flags-marker-engaged.txt" flags engaged)
  add_test(NAME os_chain_inplace_engaged COMMAND os_chain_edge $<TARGET_FILE:osapo_test>
           $<TARGET_FILE:MockChildApo> "{c1d0f0a0-1111-4b2b-9a10-0000aabbccdd}"
           "${CMAKE_CURRENT_BINARY_DIR}/inplace-marker-engaged.txt" inplace engaged)

  set_tests_properties(os_chain_spatial os_chain_spatial_fallback os_chain_spatial_file
                       os_chain_host_engaged os_chain_edge_engaged os_chain_flags_engaged
                       os_chain_inplace_engaged
                       PROPERTIES ENVIRONMENT
                       "LIBRESPATIAL_LOG_DIR=${OS_TEST_LOG_DIR};ProgramData=${OS_TEST_PROGRAMDATA}")
endif()

# WP14 c (appended): an opt-in address sanitizer build. The default build is unchanged. The
# option instruments the C++ targets listed below and labels their tests `asan`, so that one
# command runs them in a separate tree:
#   cmake -S . -B build-asan -DBUILD_APO=ON -DBUILD_TESTING=ON -DLIBRESPATIAL_ASAN=ON
#   cmake --build build-asan --config Release
#   ctest --test-dir build-asan -C Release -L asan --output-on-failure
# Do not clear CMAKE_CXX_FLAGS: on MSVC that drops /EHsc (STATUS row 372). Per-target options are
# used because this block is appended after the targets exist. The labelled tests get the
# toolset's sanitizer runtime folder prepended to PATH, so no wrapper script is needed.
option(LIBRESPATIAL_ASAN "Instrument the C++ targets with the address sanitizer (separate build tree)" OFF)
if(LIBRESPATIAL_ASAN)
  if(NOT MSVC)
    message(FATAL_ERROR "LIBRESPATIAL_ASAN needs the MSVC toolchain")
  endif()

  set(OS_ASAN_COMPILE_TARGETS
      oscore osapo_core osapo_core_test
      osapo osapo_test MockChildApo
      os_tests null_harness os_apo_smoke
      os_chain_unit os_chain_host os_chain_edge os_hook_guard os_chain_spatial
      os_m2_upmix os_m2_layout os_m2_binaural os_m2_limiter os_m2_chain os_m2_adapter
      os_m2_procedural os_aggregation)
  foreach(tgt IN LISTS OS_ASAN_COMPILE_TARGETS)
    if(TARGET ${tgt})
      target_compile_options(${tgt} PRIVATE /fsanitize=address /Zi)
    endif()
  endforeach()

  set(OS_ASAN_LINK_TARGETS
      osapo osapo_test MockChildApo
      os_tests null_harness os_apo_smoke
      os_chain_unit os_chain_host os_chain_edge os_hook_guard os_chain_spatial
      os_m2_upmix os_m2_layout os_m2_binaural os_m2_limiter os_m2_chain os_m2_adapter
      os_m2_procedural os_aggregation)
  foreach(tgt IN LISTS OS_ASAN_LINK_TARGETS)
    if(TARGET ${tgt})
      target_link_options(${tgt} PRIVATE /DEBUG /INCREMENTAL:NO)
    endif()
  endforeach()

  # os_null_harness is left out on purpose: it gates throughput, which instrumentation slows.
  set(OS_ASAN_TESTS
      os_unit
      os_m2_upmix os_m2_layout os_m2_binaural os_m2_limiter os_m2_chain os_m2_adapter
      os_m2_procedural)
  if(BUILD_APO)
    list(APPEND OS_ASAN_TESTS
         os_chain_unit os_chain_host os_chain_edge os_chain_flags os_chain_inplace
         os_apo_smoke os_hook_guard os_chain_spatial os_chain_spatial_fallback
         os_chain_spatial_file
         os_chain_host_engaged os_chain_edge_engaged os_chain_flags_engaged
         os_chain_inplace_engaged os_aggregation)
  endif()
  # The instrumented binaries load clang_rt.asan_dynamic-x86_64.dll, which ships next to cl.exe.
  get_filename_component(OS_ASAN_RT_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
  if(NOT EXISTS "${OS_ASAN_RT_DIR}/clang_rt.asan_dynamic-x86_64.dll")
    message(FATAL_ERROR "LIBRESPATIAL_ASAN: no sanitizer runtime next to ${CMAKE_CXX_COMPILER}")
  endif()
  if(CMAKE_VERSION VERSION_LESS 3.22)
    message(FATAL_ERROR "LIBRESPATIAL_ASAN needs CMake 3.22 or later (ENVIRONMENT_MODIFICATION)")
  endif()
  file(TO_NATIVE_PATH "${OS_ASAN_RT_DIR}" OS_ASAN_RT_DIR_NATIVE)
  foreach(name IN LISTS OS_ASAN_TESTS)
    if(TEST ${name})
      set_tests_properties(${name} PROPERTIES
                           LABELS "asan"
                           ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${OS_ASAN_RT_DIR_NATIVE}")
    endif()
  endforeach()
endif()






