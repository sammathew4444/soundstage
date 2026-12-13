cmake_minimum_required(VERSION 3.21)
project(soundstage LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB soundstage_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM soundstage_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(soundstage_core STATIC ${soundstage_sources})
target_include_directories(soundstage_core PUBLIC src)
target_link_libraries(soundstage_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(soundstage_core PUBLIC -Wall -Wextra)

add_executable(soundstage src/main.cpp src/resources.qrc)
target_link_libraries(soundstage PRIVATE soundstage_core)

# The chorus, flanger and vibrato, as a LADSPA plugin PipeWire loads into the
# engine's graph. Plain C++ with no Qt, since it runs in PipeWire's process;
# built beside the app, where the engine looks for it first.
add_library(soundstage-modulation MODULE ladspa/soundstage_modulation.cpp)
target_include_directories(soundstage-modulation PRIVATE src)
set_target_properties(soundstage-modulation PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_compile_options(soundstage-modulation PRIVATE -Wall -Wextra)
add_dependencies(soundstage soundstage-modulation)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(soundstage_tests tests/soundstage_tests.cpp src/resources.qrc)
target_link_libraries(soundstage_tests PRIVATE soundstage_core Qt6::Test ${CMAKE_DL_LIBS})
# The tests load the built plugin as PipeWire does.
add_dependencies(soundstage_tests soundstage-modulation)
target_compile_definitions(soundstage_tests PRIVATE
  SOUNDSTAGE_MODULATION_PLUGIN="$<TARGET_FILE:soundstage-modulation>")
add_test(NAME soundstage_tests COMMAND soundstage_tests)
set_tests_properties(soundstage_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS soundstage RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS soundstage-modulation LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/soundstage)
install(FILES share/soundstage.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/soundstage.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/soundstage)
