# project (qpwgraph)

set (CMAKE_INCLUDE_CURRENT_DIR ON)

set (CMAKE_AUTOUIC ON)
set (CMAKE_AUTOMOC ON)
set (CMAKE_AUTORCC ON)

if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config.h)
  file (REMOVE ${CMAKE_CURRENT_SOURCE_DIR}/config.h)
endif ()
configure_file (config.h.cmake ${CMAKE_CURRENT_BINARY_DIR}/config.h)


set (HEADERS
  qpwgraph.h
  qpwgraph_config.h
  qpwgraph_canvas.h
  qpwgraph_command.h
  qpwgraph_connect.h
  qpwgraph_port.h
  qpwgraph_node.h
  qpwgraph_toposort.h
  qpwgraph_layout.h
  qpwgraph_area_layout.h
  qpwgraph_item.h
  qpwgraph_sect.h
  qpwgraph_pipewire.h
  qpwgraph_alsamidi.h
  qpwgraph_alsamidi.h
  qpwgraph_patchbay.h
  qpwgraph_patchman.h
  qpwgraph_systray.h
  qpwgraph_thumb.h
  qpwgraph_main.h
  qpwgraph_options.h
  qpwgraph_palette.h
)

set (SOURCES
  qpwgraph.cpp
  qpwgraph_config.cpp
  qpwgraph_canvas.cpp
  qpwgraph_command.cpp
  qpwgraph_connect.cpp
  qpwgraph_port.cpp
  qpwgraph_node.cpp
  qpwgraph_toposort.cpp
  qpwgraph_layout.cpp
  qpwgraph_area_layout.cpp
  qpwgraph_item.cpp
  qpwgraph_sect.cpp
  qpwgraph_pipewire.cpp
  qpwgraph_alsamidi.cpp
  qpwgraph_patchbay.cpp
  qpwgraph_patchman.cpp
  qpwgraph_systray.cpp
  qpwgraph_thumb.cpp
  qpwgraph_main.cpp
  qpwgraph_options.cpp
  qpwgraph_palette.cpp
)

set (FORMS
  qpwgraph_main.ui
  qpwgraph_options.ui
  qpwgraph_palette.ui
)

set (RESOURCES
  qpwgraph.qrc
)

add_library (qpwgraph_core OBJECT
  ${HEADERS}
  ${SOURCES}
  ${FORMS}
  ${RESOURCES}
)

# Share the GUI implementation between the application and the canvas tests.
# This also keeps the tests on the exact same compiled code as the application.
if (CMAKE_CONFIGURATION_TYPES)
  set (QPWGRAPH_AUTOGEN_INCLUDE "${CMAKE_CURRENT_BINARY_DIR}/qpwgraph_core_autogen/include_$<CONFIG>")
else ()
  set (QPWGRAPH_AUTOGEN_INCLUDE "${CMAKE_CURRENT_BINARY_DIR}/qpwgraph_core_autogen/include")
endif ()
target_include_directories (qpwgraph_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${QPWGRAPH_AUTOGEN_INCLUDE})
target_compile_features (qpwgraph_core PUBLIC cxx_std_20)

add_executable (${PROJECT_NAME} qpwgraph_entry.cpp)
target_link_libraries (${PROJECT_NAME} PRIVATE qpwgraph_core)

# Add some debugger flags.
if (CONFIG_DEBUG AND UNIX AND NOT APPLE)
  set (CONFIG_DEBUG_OPTIONS -g -fsanitize=address -fno-omit-frame-pointer)
  target_compile_options (qpwgraph_core PUBLIC ${CONFIG_DEBUG_OPTIONS})
  target_link_options (qpwgraph_core INTERFACE ${CONFIG_DEBUG_OPTIONS})
endif ()

set_target_properties (qpwgraph_core PROPERTIES C_STANDARD 99)
set_target_properties (qpwgraph_core PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED TRUE
)

include(FindPkgConfig)
pkg_check_modules (PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
if (PIPEWIRE_FOUND)
  target_link_libraries (qpwgraph_core PUBLIC PkgConfig::PIPEWIRE)
else ()
  message (WARNING "*** PipeWire library not found.")
endif ()

if (CONFIG_ALSA_MIDI)
  pkg_check_modules (ALSA REQUIRED IMPORTED_TARGET alsa)
  if (ALSA_FOUND)
    target_link_libraries (qpwgraph_core PUBLIC PkgConfig::ALSA)
  endif ()
endif ()

target_link_libraries (qpwgraph_core PUBLIC Qt${QT_VERSION_MAJOR}::Widgets)
target_link_libraries (qpwgraph_core PUBLIC Qt${QT_VERSION_MAJOR}::Xml)
target_link_libraries (qpwgraph_core PUBLIC Qt${QT_VERSION_MAJOR}::Svg)

if (CONFIG_SYSTEM_TRAY)
  target_link_libraries (qpwgraph_core PUBLIC Qt${QT_VERSION_MAJOR}::Network)
endif ()

if (BUILD_TESTING)
  add_executable (qpwgraph_arrange_test ../tests/arrange_test.cpp)
  target_link_libraries (qpwgraph_arrange_test PRIVATE qpwgraph_core)
  # Independent parts, so that they can run in parallel.
  foreach (part repeatable-chains repeatable-stages undo selection dragging connecting
      port-range new-nodes-chains new-nodes-stages migration comparison)
    add_test (NAME arrange_${part} COMMAND qpwgraph_arrange_test ${part})
    set_tests_properties (arrange_${part} PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endforeach ()
endif ()

install (TARGETS ${PROJECT_NAME} RUNTIME
  DESTINATION ${CMAKE_INSTALL_BINDIR})
install (FILES images/${PROJECT_NAME}.png
  RENAME org.rncbc.${PROJECT_NAME}.png
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/32x32/apps)
install (FILES images/${PROJECT_NAME}.svg
  RENAME org.rncbc.${PROJECT_NAME}.svg
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install (FILES appdata/org.rncbc.${PROJECT_NAME}.desktop
  DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install (FILES appdata/org.rncbc.${PROJECT_NAME}.metainfo.xml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install (FILES mimetypes/org.rncbc.${PROJECT_NAME}.xml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages)
install (FILES mimetypes/org.rncbc.${PROJECT_NAME}.application-x-${PROJECT_NAME}-patchbay.png
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/32x32/mimetypes)
install (FILES mimetypes/org.rncbc.${PROJECT_NAME}.application-x-${PROJECT_NAME}-patchbay.svg
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/mimetypes)
install (FILES man1/${PROJECT_NAME}.1
  DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)

