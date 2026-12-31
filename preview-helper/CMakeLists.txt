cmake_minimum_required(VERSION 3.24)
project(mactype_preview LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "mactype-preview is a Windows-only program")
endif()

if(NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
  message(FATAL_ERROR "mactype-preview must be configured with -A x64")
endif()

add_executable(mactype-preview
  main.cpp
  preview_runtime.cpp
  protocol.cpp
  json_document.cpp
  png_encoder.cpp
  installation_check.cpp
  include/generated_settings.h
  include/generated_native_preview.h
  include/json_document.h
  include/png_encoder.h
  include/installation_check.h
  include/legacy_control_center.h
  include/preview_runtime.h
  include/protocol.h
)
target_compile_features(mactype-preview PRIVATE cxx_std_20)
target_include_directories(mactype-preview PRIVATE include)
target_compile_definitions(mactype-preview PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(mactype-preview PRIVATE windowscodecs ole32 shlwapi comctl32 comdlg32 uxtheme)
if(MSVC)
  target_compile_options(mactype-preview PRIVATE /W4 /WX /permissive- /utf-8 /guard:cf)
  target_link_options(mactype-preview PRIVATE /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(protocol-tests tests/protocol_tests.cpp protocol.cpp include/protocol.h)
  target_compile_features(protocol-tests PRIVATE cxx_std_20)
  target_include_directories(protocol-tests PRIVATE include)
  if(MSVC)
    target_compile_options(protocol-tests PRIVATE /W4 /WX /permissive- /utf-8)
  endif()
  add_test(NAME protocol-tests COMMAND protocol-tests)

  add_library(fake-mactype SHARED tests/fake_mactype.cpp tests/fake_mactype.def)
  target_include_directories(fake-mactype PRIVATE include)
  target_compile_features(fake-mactype PRIVATE cxx_std_20)
  target_compile_definitions(fake-mactype PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_target_properties(fake-mactype PROPERTIES OUTPUT_NAME MacType64 PREFIX "")

  add_library(fake-easyhook SHARED tests/fake_easyhook.cpp)
  target_compile_features(fake-easyhook PRIVATE cxx_std_20)
  target_compile_definitions(fake-easyhook PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_target_properties(fake-easyhook PROPERTIES OUTPUT_NAME EasyHK64 PREFIX "")

  file(GENERATE OUTPUT "$<TARGET_FILE_DIR:fake-mactype>/MacType.ini"
       CONTENT "[FreeType]\r\nNormalWeight=0\r\nGammaValue=1.0\r\n")

  add_executable(preview-unit-tests tests/unit_tests.cpp json_document.cpp png_encoder.cpp
                 installation_check.cpp)
  target_include_directories(preview-unit-tests PRIVATE include)
  target_compile_features(preview-unit-tests PRIVATE cxx_std_20)
  target_compile_definitions(preview-unit-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(preview-unit-tests PRIVATE windowscodecs ole32)
  if(MSVC)
    target_compile_options(preview-unit-tests PRIVATE /W4 /WX /permissive- /utf-8)
  endif()
  add_test(NAME preview-unit-tests COMMAND preview-unit-tests)

  add_executable(runtime-tests tests/runtime_tests.cpp preview_runtime.cpp protocol.cpp
                 json_document.cpp png_encoder.cpp installation_check.cpp)
  target_include_directories(runtime-tests PRIVATE include)
  target_compile_features(runtime-tests PRIVATE cxx_std_20)
  target_compile_definitions(runtime-tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(runtime-tests PRIVATE windowscodecs ole32 shlwapi comctl32 comdlg32 uxtheme)
  add_dependencies(runtime-tests fake-mactype fake-easyhook)
  if(MSVC)
    target_compile_options(fake-mactype PRIVATE /W4 /WX /permissive- /utf-8)
    target_compile_options(fake-easyhook PRIVATE /W4 /WX /permissive- /utf-8)
    target_compile_options(runtime-tests PRIVATE /W4 /WX /permissive- /utf-8)
  endif()
  add_test(NAME runtime-tests COMMAND runtime-tests "$<TARGET_FILE_DIR:fake-mactype>")

  add_executable(manual-launch-target tests/manual_launch_target.cpp)
  target_compile_features(manual-launch-target PRIVATE cxx_std_20)
  target_compile_definitions(manual-launch-target PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  if(MSVC)
    target_compile_options(manual-launch-target PRIVATE /W4 /WX /permissive- /utf-8)
  endif()
endif()
