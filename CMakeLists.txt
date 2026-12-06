cmake_minimum_required(VERSION 3.24)
project(BLACK_CORE VERSION 0.5.0 LANGUAGES CXX)
if(NOT WIN32)
  message(FATAL_ERROR "BLACK//CORE is a Windows application and must be built on Windows.")
endif()
enable_language(RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# WebView2LoaderStatic is built against the static CRT (/MT)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(WEBVIEW2_PACKAGE_DIR "${CMAKE_SOURCE_DIR}/packages/Microsoft.Web.WebView2")
if(NOT EXISTS "${WEBVIEW2_PACKAGE_DIR}/build/native/include/WebView2.h")
  message(FATAL_ERROR "WebView2 SDK not found. Run build.ps1 to restore NuGet packages.")
endif()

add_executable(BLACK_CORE WIN32
  src/main.cpp src/telemetry.cpp src/tweaks.cpp src/diagnostics.cpp
  src/network.cpp src/bench.cpp src/profiles.cpp src/bridge.cpp
  resources/app.rc resources/app.manifest)
target_include_directories(BLACK_CORE PRIVATE "${WEBVIEW2_PACKAGE_DIR}/build/native/include")
target_link_directories(BLACK_CORE PRIVATE "${WEBVIEW2_PACKAGE_DIR}/build/native/x64")
target_link_libraries(BLACK_CORE PRIVATE
  WebView2LoaderStatic iphlpapi ws2_32 version ole32 oleaut32 shlwapi comctl32
  pdh dxgi powrprof advapi32 shell32 dwmapi user32)
target_compile_definitions(BLACK_CORE PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_compile_options(BLACK_CORE PRIVATE /W4 /permissive- /EHsc /utf-8 /guard:cf /GS)
target_link_options(BLACK_CORE PRIVATE /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /guard:cf /CETCOMPAT)
add_custom_command(TARGET BLACK_CORE POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/web" "$<TARGET_FILE_DIR:BLACK_CORE>/web")

# ---- Launcher (update check / download / SHA-256 verify / start the app) ----
add_executable(BLACK_CORE_Launcher WIN32
  launcher/main.cpp launcher/installer.cpp src/updater.cpp
  resources/launcher.rc resources/app.manifest)
target_include_directories(BLACK_CORE_Launcher PRIVATE "${WEBVIEW2_PACKAGE_DIR}/build/native/include")
target_link_directories(BLACK_CORE_Launcher PRIVATE "${WEBVIEW2_PACKAGE_DIR}/build/native/x64")
target_link_libraries(BLACK_CORE_Launcher PRIVATE
  WebView2LoaderStatic winhttp bcrypt ole32 oleaut32 shlwapi shell32 dwmapi user32 advapi32)
target_compile_definitions(BLACK_CORE_Launcher PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_compile_options(BLACK_CORE_Launcher PRIVATE /W4 /permissive- /EHsc /utf-8 /guard:cf /GS)
target_link_options(BLACK_CORE_Launcher PRIVATE /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /guard:cf /CETCOMPAT)
add_dependencies(BLACK_CORE_Launcher BLACK_CORE)   # main target copies web/ next to the exes
