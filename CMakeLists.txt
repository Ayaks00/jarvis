cmake_minimum_required(VERSION 3.21)
project(jarvis LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)

# Библиотеки скачиваются при первой сборке, git для этого не нужен.
set(BUILD_SHARED_LIBS OFF)
set(WHISPER_BUILD_EXAMPLES OFF)
set(WHISPER_BUILD_TESTS OFF)
FetchContent_Declare(whisper URL https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.7.6.tar.gz)
FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
FetchContent_MakeAvailable(whisper json)

add_executable(jarvis WIN32 src/main.cpp src/orb.cpp src/speech.cpp src/overlay.cpp src/input.cpp src/tools.cpp src/agent.cpp)
set_target_properties(jarvis PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
target_compile_definitions(jarvis PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    # C++/WinRT для голосового вывода требует строгого режима только в speech.cpp
    set_source_files_properties(src/speech.cpp PROPERTIES
        COMPILE_OPTIONS "/permissive-;/std:c++20"  # в C++20 WinRT берёт <coroutine>, а не устаревший <experimental/coroutine>
        COMPILE_DEFINITIONS _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
    target_link_libraries(jarvis PRIVATE windowsapp)
    # Запуск от имени администратора (окно UAC один раз при старте)
    target_link_options(jarvis PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")
endif()

if(GGML_CUDA)
  target_compile_definitions(jarvis PRIVATE JARVIS_CUDA)
endif()
if(MSVC)
  target_compile_options(jarvis PRIVATE /utf-8 /W3)
else()
  target_link_options(jarvis PRIVATE -municode -static)
endif()
target_link_libraries(jarvis PRIVATE whisper nlohmann_json::nlohmann_json
  gdiplus winmm winhttp urlmon shell32 ole32 user32 gdi32 advapi32)
