cmake_minimum_required(VERSION 3.20)
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0 CACHE STRING "Minimum macOS")
project(ClearMicCore VERSION 0.4.0 LANGUAGES C CXX)
set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)
option(CLEARMIC_SANITIZE "Enable address and undefined behavior sanitizers" OFF)
if(CLEARMIC_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
set(RN ThirdParty/rnnoise)
add_library(rnnoise STATIC ${RN}/src/denoise.c ${RN}/src/rnn.c ${RN}/src/rnn_data.c
  ${RN}/src/pitch.c ${RN}/src/kiss_fft.c ${RN}/src/celt_lpc.c)
target_include_directories(rnnoise PUBLIC ${RN}/include PRIVATE ${RN}/src)
target_compile_definitions(rnnoise PRIVATE RNNOISE_BUILD)
add_library(clearmic STATIC Sources/CClearMic/Engine.cpp)
target_include_directories(clearmic PUBLIC Sources/CClearMic/include PRIVATE Sources/CClearMic)
target_compile_options(clearmic PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(clearmic PUBLIC rnnoise "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
add_executable(clearmic-probe Tests/Probe.cpp)
target_link_libraries(clearmic-probe PRIVATE clearmic)
add_executable(clearmic-tests Tests/CoreTests.cpp)
target_include_directories(clearmic-tests PRIVATE Sources/CClearMic)
target_link_libraries(clearmic-tests PRIVATE clearmic)
enable_testing()
add_test(NAME core COMMAND clearmic-tests)
add_executable(clearmic-callback-tests Tests/CallbackTests.cpp)
target_include_directories(clearmic-callback-tests PRIVATE Sources/CClearMic/include Sources/CClearMic)
target_link_libraries(clearmic-callback-tests PRIVATE rnnoise "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
add_test(NAME callbacks COMMAND clearmic-callback-tests)
set_tests_properties(core callbacks PROPERTIES TIMEOUT 30)
add_executable(clearmic-tuning-tests Tests/MicrophoneTuningTests.cpp)
target_include_directories(clearmic-tuning-tests PRIVATE Sources/CClearMic)
target_link_libraries(clearmic-tuning-tests PRIVATE clearmic)
add_test(NAME microphone-tuning COMMAND clearmic-tuning-tests)
set_tests_properties(microphone-tuning PROPERTIES TIMEOUT 10)
add_executable(clearmic-voice-tests Tests/VoiceToolsTests.cpp)
target_include_directories(clearmic-voice-tests PRIVATE Sources/CClearMic)
target_link_libraries(clearmic-voice-tests PRIVATE clearmic)
add_test(NAME voice-tools COMMAND clearmic-voice-tests)
set_tests_properties(voice-tools PROPERTIES TIMEOUT 15)

# Compile the production Swift selection/routing service with a fake backend.
# This test never calls the real default-device writer or requires a desktop.
set(DEVICE_TEST_SOURCES
  ${CMAKE_CURRENT_SOURCE_DIR}/Sources/ClearMic/AudioDevice.swift
  ${CMAKE_CURRENT_SOURCE_DIR}/Sources/ClearMic/SystemMicrophone.swift
  ${CMAKE_CURRENT_SOURCE_DIR}/Sources/ClearMic/GlobalMuteShortcut.swift
  ${CMAKE_CURRENT_SOURCE_DIR}/Tests/DeviceRoutingTests.swift)
set(DEVICE_TEST_BINARY ${CMAKE_CURRENT_BINARY_DIR}/clearmic-device-tests)
add_custom_command(OUTPUT ${DEVICE_TEST_BINARY}
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/swift-test-cache
  COMMAND xcrun swiftc -swift-version 5 -parse-as-library
    -target ${CMAKE_SYSTEM_PROCESSOR}-apple-macosx${CMAKE_OSX_DEPLOYMENT_TARGET}
    -module-cache-path ${CMAKE_CURRENT_BINARY_DIR}/swift-test-cache
    -framework Foundation -framework CoreAudio -framework Carbon ${DEVICE_TEST_SOURCES} -o ${DEVICE_TEST_BINARY}
  DEPENDS ${DEVICE_TEST_SOURCES} VERBATIM)
add_custom_target(clearmic-device-test-build ALL DEPENDS ${DEVICE_TEST_BINARY})
add_test(NAME device-routing COMMAND ${DEVICE_TEST_BINARY})
set_tests_properties(device-routing PROPERTIES TIMEOUT 10)
