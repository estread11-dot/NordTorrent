cmake_minimum_required(VERSION 3.28)
project(NordTorrent VERSION 1.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(NOT MSVC)
  message(FATAL_ERROR "Проект рассчитан на Visual C++ (Visual Studio 2022 или новее).")
endif()

find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Network Multimedia MultimediaWidgets Test)
find_package(LibtorrentRasterbar 2.1 CONFIG REQUIRED)

add_compile_options(/utf-8 /W4 /permissive- /Zc:__cplusplus /EHsc /wd4702)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 QT_NO_CAST_TO_ASCII QT_NO_FOREACH)
# Защитные средства компоновщика.
add_compile_options(/guard:cf /sdl)
add_link_options(/guard:cf /DYNAMICBASE /NXCOMPAT /CETCOMPAT)
# Отладочные сведения ложатся рядом, в .pdb. В поставку они не входят, но без них не разобрать сбой.
add_compile_options(/Z7)
add_link_options(/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO /PDBALTPATH:%_PDB%)

# ---------------------------------------------------------------- Ядро
add_library(nord_core STATIC
  src/core/Antivirus.cpp src/core/Antivirus.h
  src/core/AtomicFile.cpp src/core/AtomicFile.h
  src/core/BoundRelay.cpp src/core/BoundRelay.h
  src/core/DiskProbe.cpp src/core/DiskProbe.h
  src/core/Engine.cpp src/core/Engine.h src/core/EngineCommands.cpp src/core/EngineFolders.cpp src/core/EngineStream.cpp src/core/EngineImpl.h
  src/core/Format.cpp src/core/Format.h
  src/core/Log.cpp src/core/Log.h
  src/core/LtBridge.h
  src/core/Media.cpp src/core/Media.h
  src/core/NetAdapters.cpp src/core/NetAdapters.h
  src/core/PathGuard.cpp src/core/PathGuard.h
  src/core/Redact.cpp src/core/Redact.h
  src/core/Settings.cpp src/core/Settings.h
  src/core/StreamPipe.cpp src/core/StreamPipe.h
  src/core/StreamServer.cpp src/core/StreamServer.h
  src/core/Advanced.cpp src/core/Advanced.h
  src/core/TorrentCreator.cpp src/core/TorrentCreator.h
  src/core/TorrentMeta.cpp src/core/TorrentMeta.h
  src/core/Types.h src/core/Version.h)
target_include_directories(nord_core PUBLIC src)
target_link_libraries(nord_core PUBLIC Qt6::Core Qt6::Network PRIVATE LibtorrentRasterbar::torrent-rasterbar advapi32 iphlpapi ole32 oleaut32 shell32 crypt32)

# ---------------------------------------------------------------- Интерфейс
file(GLOB NORD_UI CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h src/platform/*.cpp src/platform/*.h src/app/App.cpp src/app/App.h src/app/SingleInstance.cpp src/app/SingleInstance.h)
add_library(nord_ui STATIC ${NORD_UI})
target_link_libraries(nord_ui PUBLIC nord_core Qt6::Widgets PRIVATE Qt6::Multimedia Qt6::MultimediaWidgets shell32 shlwapi ole32 advapi32 user32 dwmapi powrprof)

# Qt ищет рядом с программой модули окон, системного оформления, защищённых соединений
# и воспроизведения. Последнему нужны ещё и библиотеки FFmpeg.
set(NORD_QT_PLUGINS ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/Qt6/plugins)
file(GLOB NORD_FFMPEG ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/av*.dll ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/sw*.dll
     ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/dav1d.dll)
add_custom_target(qt_plugins
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/platforms
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NORD_QT_PLUGINS}/platforms/qwindows.dll ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/platforms/
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/styles
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NORD_QT_PLUGINS}/styles/qmodernwindowsstyle.dll ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/styles/
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/tls
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NORD_QT_PLUGINS}/tls/qschannelbackend.dll ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/tls/
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/multimedia
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NORD_QT_PLUGINS}/multimedia/ffmpegmediaplugin.dll ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/multimedia/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NORD_FFMPEG} ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/
  VERBATIM)

# ---------------------------------------------------------------- Значок программы
# Рисуется тем же кодом, что и в окне, и попадает в .exe через ресурсы.
add_executable(make_icon tools/make_icon.cpp)
target_link_libraries(make_icon PRIVATE nord_ui)
add_dependencies(make_icon qt_plugins)

# ---------------------------------------------------------------- Программа
set(NORD_RES resources/app.qrc resources/app.rc)
set_source_files_properties(resources/app.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/resources/nordtorrent.ico;${CMAKE_SOURCE_DIR}/resources/torrentfile.ico;${CMAKE_SOURCE_DIR}/resources/app.manifest")
set(CMAKE_AUTORCC ON)
add_executable(NordTorrent WIN32 src/app/main.cpp ${NORD_RES})
target_link_libraries(NordTorrent PRIVATE nord_ui)
add_dependencies(NordTorrent qt_plugins)
# Манифест берётся из ресурсов, второй компоновщику не нужен.
target_link_options(NordTorrent PRIVATE /MANIFEST:NO)

# ---------------------------------------------------------------- Проверки
option(NORD_TESTS "Собирать проверки" ON)
if(NORD_TESTS)
  # Та же программа плюс канал управления для сквозных проверок (tests/e2e).
  add_executable(NordTorrentTest WIN32 src/app/main.cpp src/testing/Automation.cpp src/testing/Automation.h ${NORD_RES})
  target_compile_definitions(NordTorrentTest PRIVATE NORD_AUTOMATION)
  target_link_libraries(NordTorrentTest PRIVATE nord_ui Qt6::Test)
  target_link_options(NordTorrentTest PRIVATE /MANIFEST:NO)
  add_dependencies(NordTorrentTest qt_plugins)

  # Показывает, на чём остановилась зависшая программа.
  add_executable(stacks tests/tools/stacks.cpp)
  target_link_libraries(stacks PRIVATE dbghelp)

  # Ролики для проверок плеера.
  add_executable(make_video tests/tools/make_video.cpp)
  foreach(lib avformat avcodec avutil)
    target_link_libraries(make_video PRIVATE ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib/${lib}.lib)
  endforeach()
  target_include_directories(make_video PRIVATE ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include)
  add_dependencies(make_video qt_plugins)
endif()
