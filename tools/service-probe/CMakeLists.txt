cmake_minimum_required(VERSION 3.24)

project(mactype_service_probe LANGUAGES CXX)

option(MACTYPE_ENABLE_ASAN "Instrument renderer runtime tests with AddressSanitizer" OFF)

# Renderer sources and headers built here use the renderer's own language mode
# (stdcpp23 in gdipp.vcxproj). CMake maps cxx_std_23 to /std:c++latest for
# MSVC, so the option is spelled out.
set(MACTYPE_RENDERER_CXX_STANDARD /std:c++23preview)

if(NOT WIN32)
  message(FATAL_ERROR "The MacType service probes only support Windows.")
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(PROBE_ARCH_SUFFIX 64)
else()
  set(PROBE_ARCH_SUFFIX 32)
endif()

add_library(service-probe-common STATIC
  child_process.cpp
  child_process.h
  process_observation.cpp
  process_observation.h
  probe_common.cpp
  probe_common.h
  probe_io.cpp
  render_probe.cpp
  render_probe.h
  render_support.h
  snapshot_json.cpp
  snapshot_json.h
  win32_support.cpp
  win32_support.h
)
target_compile_options(service-probe-common PUBLIC ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(service-probe-common PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(service-probe-common PUBLIC advapi32 bcrypt dwrite gdi32 shell32 user32 version)

add_executable(probe-console probe_main.cpp)
target_link_libraries(probe-console PRIVATE service-probe-common)
set_target_properties(probe-console PROPERTIES OUTPUT_NAME "probe-console${PROBE_ARCH_SUFFIX}")

add_executable(probe-window WIN32 probe_main.cpp)
target_compile_definitions(probe-window PRIVATE SERVICE_PROBE_WINDOW=1)
target_link_libraries(probe-window PRIVATE service-probe-common)
set_target_properties(probe-window PROPERTIES OUTPUT_NAME "probe-window${PROBE_ARCH_SUFFIX}")

add_executable(probe-spawn-tree spawn_tree.cpp)
target_link_libraries(probe-spawn-tree PRIVATE service-probe-common)
set_target_properties(probe-spawn-tree PROPERTIES OUTPUT_NAME "probe-spawn-tree${PROBE_ARCH_SUFFIX}")

add_executable(probe-timeout-fixture EXCLUDE_FROM_ALL
  tests/fixtures/timeout_tree.cpp
)
target_compile_options(probe-timeout-fixture PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(probe-timeout-fixture PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
set_target_properties(probe-timeout-fixture PROPERTIES OUTPUT_NAME "probe-timeout-fixture${PROBE_ARCH_SUFFIX}")

function(add_renderer_test target)
  cmake_parse_arguments(TEST "" "MANIFEST" "" ${ARGN})
  add_executable(${target} ${TEST_UNPARSED_ARGUMENTS})
  target_compile_options(${target} PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
  target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MSVC AND TEST_MANIFEST)
    target_link_options(${target} PRIVATE
      /MANIFEST:EMBED
      "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/${TEST_MANIFEST}"
    )
  endif()
  set(MACTYPE_RENDERER_UNIT_TESTS ${MACTYPE_RENDERER_UNIT_TESTS} ${target} PARENT_SCOPE)
endfunction()

add_renderer_test(renderer-raii-tests
  tests/renderer_raii_tests.cpp
  ../../renderer/hook_lifecycle.cpp
)

add_renderer_test(hook-lifecycle-tests
  tests/hook_lifecycle_tests.cpp
  ../../renderer/hook_lifecycle.cpp
)

add_renderer_test(activation-repaint-tests
  tests/activation_repaint_tests.cpp
  ../../renderer/activation_repaint.cpp
  ../../renderer/arrival_evidence.cpp
)
target_link_libraries(activation-repaint-tests PRIVATE user32)

add_renderer_test(freetype-runtime-tests tests/freetype_runtime_tests.cpp)

add_renderer_test(private-freetype-policy-tests
  tests/private_freetype_policy_tests.cpp
  ../../renderer/private_freetype_policy.cpp
)

add_renderer_test(image-subsystem-tests
  tests/image_subsystem_tests.cpp
  ../../renderer/image_subsystem.cpp
)

add_renderer_test(module-name-tests
  tests/module_name_tests.cpp
  ../../renderer/module_name.cpp
)

add_renderer_test(path-text-tests tests/path_text_tests.cpp)

add_renderer_test(directwrite-font-cache-tests
  tests/directwrite_font_cache_tests.cpp
  ../../renderer/virtual_font_cache.cpp
)
target_link_libraries(directwrite-font-cache-tests PRIVATE bcrypt advapi32)

add_executable(startup-debug-probe tests/startup_debug_probe.cpp)
target_compile_options(startup-debug-probe PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(startup-debug-probe PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(startup-debug-probe PRIVATE /W4 /WX /permissive- /utf-8 /sdl)
target_link_libraries(startup-debug-probe PRIVATE dbghelp user32 gdi32)

add_executable(startup-stack-fixture tests/startup_stack_fixture.cpp)
target_compile_options(startup-stack-fixture PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(startup-stack-fixture PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(startup-stack-fixture PRIVATE /W4 /WX /permissive- /utf-8 /sdl)

add_renderer_test(pe-export-view-tests
  tests/pe_export_view_tests.cpp
  ../../renderer/dll.cpp
)

add_renderer_test(unload-lifecycle-tests
  tests/unload_lifecycle_tests.cpp
  ../../renderer/hookCounter.cpp
  ../../renderer/hook_lifecycle.cpp
  ../../renderer/unload_lifecycle.cpp
)

add_renderer_test(renderer-policy-tests
  tests/renderer_policy_tests.cpp
  ../../renderer/renderer_policy.cpp
  ../../renderer/profile_runtime.cpp
  ../../renderer/font_substitution.cpp
)

add_renderer_test(renderer-activation-tests
  tests/renderer_activation_tests.cpp
  ../../renderer/renderer_activation.cpp
  ../../renderer/hookCounter.cpp
  ../../renderer/hook_lifecycle.cpp
  ../../renderer/renderer_policy.cpp
  ../../renderer/profile_runtime.cpp
  ../../renderer/font_substitution.cpp
)

add_renderer_test(font-substitution-tests
  tests/font_substitution_tests.cpp
  ../../renderer/font_substitution.cpp
)

add_renderer_test(bold-face-selection-tests
  tests/bold_face_selection_tests.cpp
  ../../renderer/bold_face_selection.cpp
)

add_renderer_test(directwrite-virtual-font-tests
  tests/directwrite_virtual_font_tests.cpp
  ../../renderer/directwrite_virtual_font.cpp
  ../../renderer/sfnt_names.cpp
  ../../renderer/virtual_font_cache.cpp
)
target_link_libraries(directwrite-virtual-font-tests PRIVATE dwrite bcrypt advapi32)

set(MACTYPE_PROBE_FREETYPE_ROOT "" CACHE PATH
  "Root of the prepared FreeType headers and architecture libraries")
if(MACTYPE_PROBE_FREETYPE_ROOT)
  target_include_directories(directwrite-virtual-font-tests PRIVATE
    "${MACTYPE_PROBE_FREETYPE_ROOT}/freetype/include"
  )
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(MACTYPE_PROBE_FREETYPE_ARCH freetype-x64)
  else()
    set(MACTYPE_PROBE_FREETYPE_ARCH freetype-x86)
  endif()
  target_link_libraries(directwrite-virtual-font-tests PRIVATE
    "${MACTYPE_PROBE_FREETYPE_ROOT}/${MACTYPE_PROBE_FREETYPE_ARCH}/Release/freetype.lib"
  )
  target_compile_definitions(directwrite-virtual-font-tests PRIVATE
    MACTYPE_PROBE_HAVE_FREETYPE=1
  )
endif()

add_renderer_test(directwrite-alias-policy-tests
  tests/directwrite_alias_policy_tests.cpp
  ../../renderer/directwrite_alias_policy.cpp
  ../../renderer/font_substitution.cpp
)

add_renderer_test(directwrite-readiness-tests
  tests/directwrite_readiness_tests.cpp
)
target_link_libraries(directwrite-readiness-tests PRIVATE dwrite)

add_renderer_test(arrival-evidence-tests
  tests/arrival_evidence_tests.cpp
  ../../renderer/arrival_evidence.cpp
)
target_link_libraries(arrival-evidence-tests PRIVATE user32 gdi32)

add_renderer_test(gdi-font-identity-tests
  tests/gdi_font_identity_tests.cpp
  ../../renderer/gdi_font_identity.cpp
  ../../renderer/arrival_evidence.cpp
)
target_link_libraries(gdi-font-identity-tests PRIVATE user32 gdi32)

add_renderer_test(runtime-pointer-tests
  tests/runtime_pointer_tests.cpp
  ../../renderer/runtime_pointer.cpp
)

add_renderer_test(profile-text-tests
  tests/profile_text_tests.cpp
  ../../renderer/profile_text.cpp
  MANIFEST tests/utf8_active_code_page.manifest
)
target_link_libraries(profile-text-tests PRIVATE advapi32)

add_renderer_test(unity-font-hook-tests
  tests/unity_font_hook_tests.cpp
  ../../renderer/sfnt_names.cpp
  ../../renderer/unity_font_catalog.cpp
  ../../renderer/unity_font_evidence.cpp
  ../../renderer/unity_font_hook_core.cpp
  ../../renderer/unity_font_selection_context.cpp
  ../../renderer/renderer_policy.cpp
  ../../renderer/font_substitution.cpp
)

add_executable(unity-font-catalog-probe
  tests/unity_font_catalog_probe.cpp
  ../../renderer/sfnt_names.cpp
  ../../renderer/unity_font_catalog.cpp
  ../../renderer/unity_font_evidence.cpp
  ../../renderer/unity_font_hook_core.cpp
  ../../renderer/font_substitution.cpp
)
target_compile_options(unity-font-catalog-probe PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(unity-font-catalog-probe PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

add_executable(renderer-profile-probe tests/renderer_profile_probe.cpp)
target_compile_options(renderer-profile-probe PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(renderer-profile-probe PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
set_target_properties(renderer-profile-probe PROPERTIES
  OUTPUT_NAME "renderer-profile-probe${PROBE_ARCH_SUFFIX}"
)

add_executable(bold-substitution-probe tests/bold_substitution_probe.cpp)
target_link_libraries(bold-substitution-probe PRIVATE service-probe-common)
set_target_properties(bold-substitution-probe PROPERTIES
  OUTPUT_NAME "bold-substitution-probe${PROBE_ARCH_SUFFIX}"
)

add_executable(browser-launch-gate browser_launch_gate.cpp)
target_link_libraries(browser-launch-gate PRIVATE service-probe-common)
set_target_properties(browser-launch-gate PROPERTIES OUTPUT_NAME "browser-launch-gate${PROBE_ARCH_SUFFIX}")

add_library(dwritecore-proxy SHARED
  tests/fixtures/dwritecore_proxy.cpp
  tests/fixtures/dwritecore_proxy.def
)
target_compile_options(dwritecore-proxy PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(dwritecore-proxy PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(dwritecore-proxy PRIVATE dwrite)
set_target_properties(dwritecore-proxy PROPERTIES PREFIX "" OUTPUT_NAME "DWriteCore")

add_executable(dwritecore-contract-probe tests/dwritecore_contract_probe.cpp)
target_compile_options(dwritecore-contract-probe PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(dwritecore-contract-probe PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
)
set_target_properties(dwritecore-contract-probe PROPERTIES
  OUTPUT_NAME "dwritecore-contract-probe${PROBE_ARCH_SUFFIX}"
)

add_executable(relay-policy-probe tests/relay_policy_probe.cpp)
target_compile_options(relay-policy-probe PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(relay-policy-probe PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
)
set_target_properties(relay-policy-probe PROPERTIES
  OUTPUT_NAME "relay-policy-probe${PROBE_ARCH_SUFFIX}"
)

add_executable(relay-policy-gui-child WIN32 tests/relay_policy_gui_child.cpp)
target_compile_options(relay-policy-gui-child PRIVATE ${MACTYPE_RENDERER_CXX_STANDARD})
target_compile_definitions(relay-policy-gui-child PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(relay-policy-gui-child PRIVATE shell32)
set_target_properties(relay-policy-gui-child PROPERTIES
  OUTPUT_NAME "relay-policy-gui-child${PROBE_ARCH_SUFFIX}"
)
add_dependencies(relay-policy-probe relay-policy-gui-child)

enable_testing()
find_program(MACTYPE_PROBE_POWERSHELL NAMES pwsh REQUIRED)
add_custom_target(renderer-unit-tests DEPENDS ${MACTYPE_RENDERER_UNIT_TESTS})
foreach(target IN LISTS MACTYPE_RENDERER_UNIT_TESTS)
  add_test(NAME ${target} COMMAND "${MACTYPE_PROBE_POWERSHELL}"
    -NoLogo -NoProfile -NonInteractive -File
    "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/ci/Invoke-ProbeDesktop.ps1"
    -Executable $<TARGET_FILE:${target}> -TimeoutSeconds 120
  )
  set_tests_properties(${target} PROPERTIES LABELS "renderer-unit" TIMEOUT 150)
endforeach()

if(MSVC)
  foreach(target ${MACTYPE_RENDERER_UNIT_TESTS} service-probe-common probe-console probe-window probe-spawn-tree probe-timeout-fixture unity-font-catalog-probe renderer-profile-probe bold-substitution-probe browser-launch-gate dwritecore-proxy dwritecore-contract-probe relay-policy-probe relay-policy-gui-child)
    target_compile_options(${target} PRIVATE /W4 /WX /permissive- /utf-8 /sdl)
  endforeach()
  foreach(target probe-console probe-window probe-spawn-tree probe-timeout-fixture renderer-profile-probe bold-substitution-probe browser-launch-gate dwritecore-contract-probe relay-policy-probe relay-policy-gui-child)
    target_link_options(${target} PRIVATE
      /MANIFEST:EMBED
      "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/probe.manifest"
    )
  endforeach()
  if(MACTYPE_ENABLE_ASAN)
    foreach(target IN LISTS MACTYPE_RENDERER_UNIT_TESTS)
      target_compile_options(${target} PRIVATE /fsanitize=address /Zi)
      target_link_options(${target} PRIVATE /INCREMENTAL:NO)
    endforeach()
  endif()
endif()
