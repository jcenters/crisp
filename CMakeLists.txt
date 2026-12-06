cmake_minimum_required(VERSION 3.21)
project(crisp LANGUAGES CXX)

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
file(GLOB crisp_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM crisp_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(crisp_core STATIC ${crisp_sources})
target_include_directories(crisp_core PUBLIC src)
target_link_libraries(crisp_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(crisp_core PUBLIC -Wall -Wextra)

add_executable(crisp src/main.cpp src/resources.qrc)
target_link_libraries(crisp PRIVATE crisp_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(crisp_tests tests/crisp_tests.cpp src/resources.qrc)
target_link_libraries(crisp_tests PRIVATE crisp_core Qt6::Test)
add_test(NAME crisp_tests COMMAND crisp_tests)
set_tests_properties(crisp_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
add_test(NAME crisp_cli_tests COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/test_cli.py $<TARGET_FILE:crisp>)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS crisp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/crisp.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/crisp.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/crisp)
