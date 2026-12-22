cmake_minimum_required(VERSION 3.21)

# Wie Qt mit MSVC: dynamische Laufzeit (/MD), gilt auch für gentl_wrapper als Teilprojekt.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

project(gtw_viewer VERSION 0.6.3 LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "nur 64 Bit")
endif()

# gentl_wrapper aus dem Nachbarordner. Fehlt er, lädt CMake den Stand GTW_TAG von GitHub.
set(GTW_TAG v1.8.2)
set(GTW_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../gentl_wrapper" CACHE PATH "Quelltext von gentl_wrapper")
if(EXISTS ${GTW_SOURCE_DIR}/CMakeLists.txt)
  add_subdirectory(${GTW_SOURCE_DIR} gentl_wrapper)
else()
  message(STATUS "gentl_wrapper fehlt unter ${GTW_SOURCE_DIR}, lade ${GTW_TAG} von GitHub")
  include(FetchContent)
  FetchContent_Declare(gentl_wrapper GIT_REPOSITORY https://github.com/grei88/gentl_wrapper.git
                       GIT_TAG ${GTW_TAG} GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(gentl_wrapper)
endif()

# Die QRhi-Klassen garantieren keine Kompatibilität zwischen Qt-Versionen, deshalb ist die Qt-Version festgelegt.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.11 REQUIRED COMPONENTS Widgets GuiPrivate Multimedia ShaderTools)
qt_standard_project_setup()

function(viewer_options target)
  set_target_properties(${target} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX /utf-8 /permissive-)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
  endif()
endfunction()

# Bildverarbeitung ohne Qt, damit sie sich einzeln testen lässt.
find_package(Threads REQUIRED)
add_library(imaging STATIC
  src/analysis.cpp src/analysis.h
  src/colormap.h
  src/convert.cpp src/convert.h
  src/excerpt.cpp src/excerpt.h
  src/frame.h
  src/pixelformat.cpp src/pixelformat.h
  src/roi.cpp src/roi.h
  src/sequencefile.cpp src/sequencefile.h
  src/synthetic.cpp src/synthetic.h
  src/threadpool.cpp src/threadpool.h
  src/unpack.cpp src/unpack.h
  src/unpack_avx2.cpp)
target_include_directories(imaging PUBLIC src)
target_link_libraries(imaging PUBLIC Threads::Threads)
viewer_options(imaging)
set_target_properties(imaging PROPERTIES AUTOMOC OFF AUTOUIC OFF)
if(MSVC)
  set_source_files_properties(src/unpack_avx2.cpp PROPERTIES COMPILE_OPTIONS /arch:AVX2)
else()
  set_source_files_properties(src/unpack_avx2.cpp PROPERTIES COMPILE_OPTIONS -mavx2)
endif()

# Kamera und Suche, ohne Oberfläche.
qt_add_library(core STATIC
  src/analyzer.cpp src/analyzer.h
  src/camerasource.cpp src/camerasource.h
  src/cameracontrol.cpp src/cameracontrol.h
  src/discovery.cpp src/discovery.h
  src/features.cpp src/features.h
  src/playback.cpp src/playback.h
  src/recorder.cpp src/recorder.h
  src/session.cpp src/session.h
  src/videowriter.cpp src/videowriter.h)
target_link_libraries(core PUBLIC imaging gentl_wrapper Qt6::Core Qt6::Multimedia)
viewer_options(core)

qt_add_executable(gtw_viewer WIN32
  src/appstyle.h
  src/bench.cpp src/bench.h
  src/charts.cpp src/charts.h
  src/discoverydialog.cpp src/discoverydialog.h
  src/featurepanel.cpp src/featurepanel.h
  src/imageview.cpp src/imageview.h
  src/main.cpp
  src/mainwindow.cpp src/mainwindow.h
  src/numberbox.h
  src/quickpanel.cpp src/quickpanel.h
  src/recordpanel.cpp src/recordpanel.h
  src/roieditor.cpp src/roieditor.h
  src/valuecontrol.cpp src/valuecontrol.h)
target_link_libraries(gtw_viewer PRIVATE core Qt6::Widgets Qt6::GuiPrivate)
# Programmsymbol, erzeugt mit tools/make_icon.py
if(WIN32)
  target_sources(gtw_viewer PRIVATE resources/gtw_viewer.rc)
endif()
qt_add_resources(gtw_viewer "icon" PREFIX "/" BASE resources FILES
  resources/icon_16.png resources/icon_24.png resources/icon_32.png resources/icon_48.png resources/icon_64.png resources/icon_256.png)
target_compile_definitions(gtw_viewer PRIVATE VIEWER_VERSION="${PROJECT_VERSION}")
viewer_options(gtw_viewer)
qt_add_shaders(gtw_viewer "shaders" PREFIX "/" GLSL "330" HLSL 50 MSL 12 FILES shaders/view.vert shaders/view.frag)

# Qt-DLLs neben das Programm legen, damit es ohne PATH startet.
if(WIN32)
  add_custom_command(TARGET gtw_viewer POST_BUILD
    COMMAND Qt6::windeployqt --no-translations --no-compiler-runtime --verbose 0 $<TARGET_FILE:gtw_viewer>
    VERBATIM)
endif()

enable_testing()
add_executable(test_imaging tests/test_imaging.cpp)
target_link_libraries(test_imaging PRIVATE imaging)
viewer_options(test_imaging)
set_target_properties(test_imaging PROPERTIES AUTOMOC OFF AUTOUIC OFF)
add_test(NAME imaging COMMAND test_imaging)

add_executable(test_analysis tests/test_analysis.cpp)
target_link_libraries(test_analysis PRIVATE imaging)
viewer_options(test_analysis)
set_target_properties(test_analysis PROPERTIES AUTOMOC OFF AUTOUIC OFF)
add_test(NAME analysis COMMAND test_analysis)

add_executable(test_files tests/test_files.cpp)
target_link_libraries(test_files PRIVATE imaging)
viewer_options(test_files)
set_target_properties(test_files PROPERTIES AUTOMOC OFF AUTOUIC OFF)
add_test(NAME files COMMAND test_files)

add_executable(test_roi tests/test_roi.cpp)
target_link_libraries(test_roi PRIVATE imaging)
viewer_options(test_roi)
set_target_properties(test_roi PROPERTIES AUTOMOC OFF AUTOUIC OFF)
add_test(NAME roi COMMAND test_roi)

qt_add_executable(test_session tests/test_session.cpp tests/check.h)
target_link_libraries(test_session PRIVATE core)
viewer_options(test_session)
add_test(NAME session COMMAND test_session)

qt_add_executable(test_features tests/test_features.cpp tests/check.h)
target_link_libraries(test_features PRIVATE core)
viewer_options(test_features)
add_test(NAME features COMMAND test_features)

qt_add_executable(test_recorder tests/test_recorder.cpp tests/check.h)
target_link_libraries(test_recorder PRIVATE core Qt6::Gui)
viewer_options(test_recorder)
add_test(NAME recorder COMMAND test_recorder)
set_tests_properties(recorder PROPERTIES TIMEOUT 120)

qt_add_executable(test_recordpanel tests/test_recordpanel.cpp tests/check.h src/recordpanel.cpp src/recordpanel.h src/imageview.cpp src/imageview.h)
target_link_libraries(test_recordpanel PRIVATE core Qt6::Widgets Qt6::GuiPrivate)
viewer_options(test_recordpanel)
qt_add_shaders(test_recordpanel "record_shaders" PREFIX "/" GLSL "330" HLSL 50 MSL 12 FILES shaders/view.vert shaders/view.frag)
add_test(NAME recordpanel COMMAND test_recordpanel)
set_tests_properties(recordpanel PROPERTIES TIMEOUT 120)

foreach(kind crash hang)
  add_library(bad_${kind} MODULE tests/bad_producer.cpp)
  string(TOUPPER ${kind} define)
  target_compile_definitions(bad_${kind} PRIVATE BAD_${define})
  set_target_properties(bad_${kind} PROPERTIES PREFIX "" SUFFIX ".cti" AUTOMOC OFF AUTOUIC OFF)
  viewer_options(bad_${kind})
endforeach()
qt_add_executable(test_discovery tests/test_discovery.cpp tests/check.h src/discoverydialog.cpp src/discoverydialog.h)
target_link_libraries(test_discovery PRIVATE core Qt6::Widgets)
viewer_options(test_discovery)
add_dependencies(test_discovery gtw_viewer bad_crash bad_hang)
add_test(NAME discovery COMMAND test_discovery $<TARGET_FILE:gtw_viewer> $<TARGET_FILE:bad_crash> $<TARGET_FILE:bad_hang>)
set_tests_properties(session discovery PROPERTIES TIMEOUT 120)

qt_add_executable(test_roieditor tests/test_roieditor.cpp tests/check.h src/imageview.cpp src/imageview.h src/roieditor.cpp src/roieditor.h)
target_link_libraries(test_roieditor PRIVATE core Qt6::Widgets Qt6::GuiPrivate)
viewer_options(test_roieditor)
qt_add_shaders(test_roieditor "test_shaders" PREFIX "/" GLSL "330" HLSL 50 MSL 12 FILES shaders/view.vert shaders/view.frag)
add_test(NAME roieditor COMMAND test_roieditor)
set_tests_properties(roieditor PROPERTIES TIMEOUT 60)

qt_add_executable(test_charts tests/test_charts.cpp tests/check.h src/charts.cpp src/charts.h src/imageview.cpp src/imageview.h src/valuecontrol.cpp src/valuecontrol.h)
target_link_libraries(test_charts PRIVATE core Qt6::Widgets Qt6::GuiPrivate)
viewer_options(test_charts)
qt_add_shaders(test_charts "chart_shaders" PREFIX "/" GLSL "330" HLSL 50 MSL 12 FILES shaders/view.vert shaders/view.frag)
add_test(NAME charts COMMAND test_charts)
set_tests_properties(charts PROPERTIES TIMEOUT 60)

# Brauchen eine Kamera, deshalb kein Teil von ctest.
foreach(live live_camera live_control live_features)
  qt_add_executable(${live} tests/${live}.cpp)
  target_link_libraries(${live} PRIVATE core)
  viewer_options(${live})
endforeach()
qt_add_executable(live_panel tests/live_panel.cpp src/featurepanel.cpp src/featurepanel.h)
target_link_libraries(live_panel PRIVATE core Qt6::Widgets)
viewer_options(live_panel)
qt_add_executable(live_preview tests/live_preview.cpp src/imageview.cpp src/imageview.h src/quickpanel.cpp src/quickpanel.h src/roieditor.cpp src/roieditor.h src/valuecontrol.cpp src/valuecontrol.h)
target_link_libraries(live_preview PRIVATE core Qt6::Widgets Qt6::GuiPrivate)
viewer_options(live_preview)
qt_add_shaders(live_preview "live_shaders" PREFIX "/" GLSL "330" HLSL 50 MSL 12 FILES shaders/view.vert shaders/view.frag)
