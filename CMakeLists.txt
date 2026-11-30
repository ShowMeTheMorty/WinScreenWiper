cmake_minimum_required(VERSION 3.20)
project(WinScreenWiper LANGUAGES CXX)

add_executable(WinScreenWiper WIN32 src/main.cpp src/renderer.cpp)
target_compile_features(WinScreenWiper PRIVATE cxx_std_17)
target_compile_definitions(WinScreenWiper PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(WinScreenWiper PRIVATE d3d11 d3dcompiler dxgi windowscodecs ole32 shell32 uuid)

if(MSVC)
    target_compile_options(WinScreenWiper PRIVATE /W4)
elseif(MINGW)
    target_compile_options(WinScreenWiper PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(WinScreenWiper PRIVATE -municode -static)
endif()

add_custom_target(package_screensaver ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:WinScreenWiper>" "$<TARGET_FILE_DIR:WinScreenWiper>/WinScreenWiper.scr"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/effect.hlsl" "$<TARGET_FILE_DIR:WinScreenWiper>/effect.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/sprite.hlsl" "$<TARGET_FILE_DIR:WinScreenWiper>/sprite.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/sparkle.hlsli" "$<TARGET_FILE_DIR:WinScreenWiper>/sparkle.hlsli"
    DEPENDS WinScreenWiper
    VERBATIM)
