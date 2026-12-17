cmake_minimum_required(VERSION 3.20)
project(TunnelWarAudioTools LANGUAGES CXX)
set(UE_ENGINE_DIR "C:/Program Files/Epic Games/UE_5.8/Engine" CACHE PATH "Unreal Engine directory")
set(SNDFILE_DIR "${UE_ENGINE_DIR}/Binaries/ThirdParty/libsndfile/Win64")
find_path(RAPIDJSON_INCLUDE rapidjson/document.h REQUIRED PATHS "${UE_ENGINE_DIR}/Source/ThirdParty/RapidJSON/1.1.0")
add_executable(tw-audio main.cpp audio.cpp cues.cpp)
target_compile_features(tw-audio PRIVATE cxx_std_20)
target_compile_options(tw-audio PRIVATE /utf-8 /W4 /fp:precise /EHsc)
target_compile_definitions(tw-audio PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_include_directories(tw-audio SYSTEM PRIVATE "${RAPIDJSON_INCLUDE}")
target_link_libraries(tw-audio PRIVATE "${SNDFILE_DIR}/libsndfile-1.lib" Crypt32)
add_custom_command(TARGET tw-audio POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SNDFILE_DIR}/libsndfile-1.dll" "$<TARGET_FILE_DIR:tw-audio>/sndfile.dll")
include(CTest)
if(BUILD_TESTING)
  add_test(NAME audio-reference COMMAND ${CMAKE_COMMAND}
    "-DTOOL=$<TARGET_FILE:tw-audio>" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/reference-output" -P "${CMAKE_CURRENT_SOURCE_DIR}/verify.cmake")
endif()
