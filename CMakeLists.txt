cmake_minimum_required(VERSION 3.16)

project(tauriel
  VERSION 0.1.0
  DESCRIPTION "Linux system optimizer dashboard"
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

option(TAURIEL_STRICT "Treat all warnings as errors" ON)

add_compile_options(
  -Wall
  -Wextra
  -Wpedantic
  -Wcast-align
  -Wconversion
  -Wdouble-promotion
  -Wformat=2
  -Wimplicit-fallthrough
  -Wmisleading-indentation
  -Wnon-virtual-dtor
  -Wnull-dereference
  -Wold-style-cast
  -Woverloaded-virtual
  -Wshadow
  -Wsign-conversion
  -Wundef
  -Wunused
  -Wzero-as-null-pointer-constant
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options(
    -Wdangling-pointer
    -Wduplicated-branches
    -Wduplicated-cond
    -Wlogical-op
    -Wuseless-cast
  )
endif()

if(TAURIEL_STRICT)
  add_compile_options(-Werror)
endif()

add_compile_definitions(_GLIBCXX_ASSERTIONS)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(GTest REQUIRED)

add_executable(tauriel
  src/main.cpp
  src/dashboard/apps_page.cpp
  src/dashboard/config.cpp
  src/dashboard/i18n_table.cpp
  src/dashboard/dashboard.cpp
  src/dashboard/dashboard_page.cpp
  src/dashboard/settings_page.cpp
  src/dashboard/storage_page.cpp
  src/dashboard/system_info.cpp
  src/dashboard/chart.cpp
  include/apps_page.hpp
  include/dashboard_page.hpp
  include/settings_page.hpp
  include/storage_page.hpp
  resources/theme.qrc
)

target_include_directories(tauriel PRIVATE include)
target_link_libraries(tauriel PRIVATE Qt6::Widgets PkgConfig::SYSTEMD)
target_compile_definitions(tauriel PRIVATE
  TAURIEL_VERSION="${PROJECT_VERSION}")

enable_testing()
add_executable(system_info_test tests/system_info_test.cpp
  src/dashboard/system_info.cpp
)
target_include_directories(system_info_test PRIVATE include)
target_link_libraries(system_info_test PRIVATE GTest::gtest_main PkgConfig::SYSTEMD)
add_test(NAME system_info_test COMMAND system_info_test)

add_executable(dashboard_probe
  tests/dashboard_probe.cpp
  src/dashboard/apps_page.cpp
  src/dashboard/config.cpp
  src/dashboard/i18n_table.cpp
  src/dashboard/dashboard.cpp
  src/dashboard/dashboard_page.cpp
  src/dashboard/settings_page.cpp
  src/dashboard/storage_page.cpp
  src/dashboard/chart.cpp
  src/dashboard/system_info.cpp
  include/apps_page.hpp
  include/dashboard_page.hpp
  include/settings_page.hpp
  include/storage_page.hpp
  resources/theme.qrc
)
target_include_directories(dashboard_probe PRIVATE include)
target_link_libraries(dashboard_probe PRIVATE Qt6::Widgets PkgConfig::SYSTEMD)
target_compile_definitions(dashboard_probe PRIVATE
  TAURIEL_VERSION="${PROJECT_VERSION}")
add_test(NAME dashboard_probe COMMAND dashboard_probe)
set_tests_properties(dashboard_probe PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

include(GNUInstallDirs)
install(TARGETS tauriel RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/tauriel.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# Pixmaps, not hicolor 256x256: the logo is 748x748 and no resize tool
# runs at install time, so claiming a size would be a lie.
install(FILES resources/logo/tauriel_logo.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps RENAME tauriel.png)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/tauriel)