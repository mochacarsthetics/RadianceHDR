cmake_minimum_required(VERSION 3.20)
project(RadianceHDR LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20) # C++/WinRT needs C++20 <coroutine>; newer MSVC STL rejects the C++17 experimental fallback (STL1011)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W3 /EHsc /utf-8)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

add_library(RadianceHDRCore SHARED
    src/core/RadianceHDRCore.h
    src/core/DisplayInfo.h
    src/core/DisplayInfo.cpp
    src/core/PresetAndIni.h
    src/core/PresetAndIni.cpp
    src/core/WgcCapture.h
    src/core/WgcCapture.cpp
    src/core/HdrOverlay.h
    src/core/HdrOverlay.cpp
    src/core/CoreApi.cpp
)

set_property(TARGET RadianceHDRCore PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")

target_include_directories(RadianceHDRCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/core")
target_link_libraries(RadianceHDRCore PRIVATE
    d3d11
    dxgi
    dcomp
    d3dcompiler
    dwmapi
    windowsapp
    user32
    gdi32
)

add_executable(RadianceHDRTests
    tests/CoreTests.cpp
    src/core/DisplayInfo.cpp
    src/core/PresetAndIni.cpp
)

target_include_directories(RadianceHDRTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/core")
target_link_libraries(RadianceHDRTests PRIVATE
    RadianceHDRCore
    d3d11
    dxgi
    d3dcompiler
    user32
    gdi32
)
target_compile_definitions(RadianceHDRTests PRIVATE
    RHDR_SOURCE_DIR=L"${CMAKE_CURRENT_SOURCE_DIR}"
)
set_property(TARGET RadianceHDRTests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")

enable_testing()
add_test(NAME RadianceHDRCoreTests COMMAND RadianceHDRTests)
