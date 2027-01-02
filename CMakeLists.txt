cmake_minimum_required(VERSION 3.20)
project(RenewedEngine VERSION 0.6.0 LANGUAGES CXX RC)
add_compile_definitions(RE_VERSION="${PROJECT_VERSION}")
configure_file(windows/version.rc.in ${CMAKE_BINARY_DIR}/version.rc @ONLY)

# The Windows mod (the Android side builds on its own, see android/).
# GTA SA is a 32-bit game: configure with -A Win32.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "RenewedEngine must be built as 32-bit (use: cmake -A Win32)")
endif()
# static C runtime: the asi needs no redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_subdirectory(core)

add_library(RenewedEngine SHARED windows/main.cpp windows/audio_xaudio2.cpp windows/telemetry.cpp ${CMAKE_BINARY_DIR}/version.rc)
target_link_libraries(RenewedEngine PRIVATE core ole32)
set_target_properties(RenewedEngine PROPERTIES SUFFIX ".asi" PREFIX "" CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)

# Offline check: drives the gearbox + synth through a scripted run, writes a WAV and a CSV (no game needed).
add_executable(RenewedEngineTest tests/offline.cpp)
target_link_libraries(RenewedEngineTest PRIVATE core)
set_target_properties(RenewedEngineTest PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)

foreach(t core RenewedEngine RenewedEngineTest)
  target_compile_definitions(${t} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 _CRT_SECURE_NO_WARNINGS)
  if(MSVC)
    target_compile_options(${t} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/fp:precise;/O2;/arch:SSE2>)
  endif()
endforeach()
