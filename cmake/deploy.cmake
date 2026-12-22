# Stellt ein Paket zusammen, das ohne Installation läuft. Vorher Release bauen. Aufruf im Hauptverzeichnis:
#   cmake -DDEST=E:/gtw_viewer -P cmake/deploy.cmake
# Ein vorhandenes Paket am Ziel wird ersetzt, ein anderer nicht leerer Ordner bleibt unberührt.
cmake_minimum_required(VERSION 3.21)
get_filename_component(root ${CMAKE_CURRENT_LIST_DIR} DIRECTORY)
if(NOT DEST)
  message(FATAL_ERROR "DEST fehlt, zum Beispiel -DDEST=E:/gtw_viewer")
endif()
if(NOT BUILD)
  set(BUILD ${root}/build)
endif()
set(build ${BUILD}/Release)
# gentl_wrapper wie in CMakeLists.txt: Nachbarordner oder von FetchContent geladen.
set(gtw ${root}/../gentl_wrapper)
if(NOT EXISTS ${gtw}/LICENSE)
  set(gtw ${BUILD}/_deps/gentl_wrapper-src)
endif()
set(QT_LICENSES "C:/Qt/Licenses" CACHE PATH "Lizenztexte von Qt")

file(GLOB present "${DEST}/*")
if(present AND NOT EXISTS "${DEST}/gtw_viewer.exe")
  message(FATAL_ERROR "${DEST} ist nicht leer und kein Paket von gtw_viewer")
endif()

file(GLOB crt "C:/Program Files*/Microsoft Visual Studio/2022/*/VC/Redist/MSVC/*/x64/Microsoft.VC143.CRT")
if(NOT crt)
  message(FATAL_ERROR "MSVC-Laufzeit nicht gefunden")
endif()
list(SORT crt COMPARE NATURAL ORDER DESCENDING)
list(GET crt 0 crt)

# Nur was der Viewer braucht: Er zeichnet über Direct3D 11, OpenGL entfällt. Qt6Network braucht Qt6Multimedia.
set(files ${build}/gtw_viewer.exe)
foreach(name D3Dcompiler_47 Qt6Core Qt6Gui Qt6Multimedia Qt6Network Qt6Svg Qt6Widgets avcodec-61 avformat-61 avutil-59 swresample-5 swscale-8)
  list(APPEND files ${build}/${name}.dll)
endforeach()
foreach(name msvcp140 msvcp140_1 msvcp140_2 vcruntime140 vcruntime140_1)
  list(APPEND files ${crt}/${name}.dll)
endforeach()
foreach(f ${files})
  if(NOT EXISTS "${f}")
    message(FATAL_ERROR "${f} fehlt, erst Release bauen")
  endif()
endforeach()

file(REMOVE_RECURSE "${DEST}")
file(MAKE_DIRECTORY "${DEST}/licenses")
file(COPY ${files} DESTINATION "${DEST}")
foreach(plugin platforms styles imageformats iconengines)
  file(COPY ${build}/${plugin} DESTINATION "${DEST}")
endforeach()
file(COPY ${build}/multimedia/ffmpegmediaplugin.dll DESTINATION "${DEST}/multimedia")

file(COPY_FILE ${root}/LICENSE "${DEST}/licenses/gtw_viewer-LICENSE.txt")
file(COPY_FILE ${gtw}/LICENSE "${DEST}/licenses/gentl_wrapper-LICENSE.txt")
file(COPY_FILE ${gtw}/third_party/miniz/LICENSE "${DEST}/licenses/miniz-LICENSE.txt")
file(COPY_FILE ${gtw}/third_party/pugixml/LICENSE.md "${DEST}/licenses/pugixml-LICENSE.txt")
foreach(name LICENSE Copyright.txt ThirdPartySoftware_Listing.txt)
  if(EXISTS "${QT_LICENSES}/${name}")
    get_filename_component(plain ${name} NAME_WE)
    file(COPY_FILE "${QT_LICENSES}/${name}" "${DEST}/licenses/Qt-${plain}.txt")
  endif()
endforeach()

file(STRINGS ${root}/CMakeLists.txt project REGEX "^project\\(gtw_viewer VERSION")
string(REGEX MATCH "[0-9.]+" version "${project}")
# Auf einem Tag nur die Version, sonst mit Commit. Ohne Git (Quelltext aus dem Archiv) ebenfalls nur die Version.
execute_process(COMMAND git describe --tags --exact-match WORKING_DIRECTORY ${root}
                RESULT_VARIABLE on_tag OUTPUT_QUIET ERROR_QUIET)
set(stamp ${version})
if(NOT on_tag EQUAL 0)
  execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY ${root}
                  OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(commit)
    string(APPEND stamp " (${commit})")
  endif()
endif()
file(WRITE "${DEST}/README.txt" "gtw_viewer ${stamp}

Viewer for one camera through a GenTL producer (.cti). Windows 10 or 11, 64 bit.
No installation needed: start gtw_viewer.exe. For high data rates copy the folder to a local disk first.

The PC needs the GenTL producer of your camera, for example from the SVCam Kit or Vimba X. Producers are found through
the environment variable GENICAM_GENTL64_PATH, others can be added in the search dialog.
For GigE cameras Windows asks once for a firewall permission. Allow it, otherwise no images may arrive.

Mouse wheel   zoom            F5       start / stop
Drag          move            F6       software trigger
Ctrl+S        save image      F9       record
Double click  fit             Ctrl+O   find camera

Licenses are in the folder licenses. Qt is used under the LGPL version 3 as separate DLLs that can be replaced.
Videos are written with FFmpeg, also under the LGPL.
Qt and FFmpeg source code: https://download.qt.io/official_releases/qt/
")
message(STATUS "gtw_viewer ${stamp} -> ${DEST}")
