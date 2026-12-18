cmake_minimum_required(VERSION 3.22)
project(MR1 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(MR1_BUILD_PLUGIN "Build the MR-1 plugin and simulator (downloads JUCE)" ON)
option(MR1_BUILD_TESTS  "Build the measuring-core tests and render tool" ON)

# ---------------------------------------------------------------- measuring core
add_library(mr_dsp STATIC dsp/src/dsp.cpp)
target_include_directories(mr_dsp PUBLIC dsp/include shared/include)

# ---------------------------------------------------------------- screen renderer (plain C, shared with the firmware)
add_library(mr_render STATIC render/src/render.c render/src/font5x7.c render/src/touch.c render/src/logo.c render/src/pet.c)
target_include_directories(mr_render PUBLIC render/include shared/include)
if(NOT MSVC)
  target_link_libraries(mr_render PUBLIC m)
endif()

# ---------------------------------------------------------------- MR Link: MR Node -> MR-1, shared memory
add_library(mr_link STATIC link/src/link.cpp)
target_include_directories(mr_link PUBLIC link/include shared/include)

# ---------------------------------------------------------------- MR Link over USB: wire format (plain C, shared with the firmware)
add_library(mr_wire STATIC shared/src/wire.c)
target_include_directories(mr_wire PUBLIC shared/include)

if(MR1_BUILD_TESTS)
  enable_testing()
  add_executable(mr_tests tests/test_dsp.cpp)
  target_link_libraries(mr_tests PRIVATE mr_dsp)
  add_test(NAME dsp COMMAND mr_tests)
  add_executable(mr_link_tests tests/test_link.cpp)
  target_link_libraries(mr_link_tests PRIVATE mr_link)
  add_test(NAME link COMMAND mr_link_tests)
  add_executable(mr_wire_tests tests/test_wire.c)
  target_link_libraries(mr_wire_tests PRIVATE mr_wire)
  add_test(NAME wire COMMAND mr_wire_tests)
  add_executable(mr_touch_tests tests/test_touch.c)
  target_link_libraries(mr_touch_tests PRIVATE mr_render)
  add_test(NAME touch COMMAND mr_touch_tests)
  add_executable(mr_pet_tests tests/test_pet.c)
  target_link_libraries(mr_pet_tests PRIVATE mr_render mr_dsp)
  add_test(NAME pet COMMAND mr_pet_tests)
  foreach(t mr_tests mr_link_tests mr_wire_tests mr_touch_tests mr_pet_tests)   # the tests are asserts: keep them on in Release
    target_compile_options(${t} PRIVATE -UNDEBUG)
  endforeach()

  # renders every screen to PPM images from a generated test mix, no GUI needed
  add_executable(mr_render_demo tools/render_demo.cpp)
  target_link_libraries(mr_render_demo PRIVATE mr_dsp mr_render)
endif()

if(MR1_BUILD_PLUGIN)
  add_subdirectory(plugin)
  add_subdirectory(node)
endif()
