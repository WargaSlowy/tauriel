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
option(TAURIEL_BUILD_TESTS "Build the test suite (requires GTest)" ON)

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

set(TAURIEL_BACKEND_SOURCES
  src/core/host_info.cpp
  src/core/text_utils.cpp
  src/hardware/disk_health.cpp
  src/hardware/disk_info.cpp
  src/hardware/sensors.cpp
  src/monitoring/cpu/cpu_monitor.cpp
  src/monitoring/gpu/gpu_monitor.cpp
  src/monitoring/memory/memory_monitor.cpp
  src/monitoring/network/network_monitor.cpp
  src/monitoring/power/power_monitor.cpp
  src/monitoring/process/process_monitor.cpp
  src/monitoring/storage/storage_monitor.cpp
  src/applications/package_manager.cpp
  src/applications/startup_manager.cpp
  src/services/cleaner.cpp
)

set(TAURIEL_UI_HEADERS
  include/tauriel/ui/apps/apps_page.hpp
  include/tauriel/ui/cleaner/cleaner_page.hpp
  include/tauriel/ui/dashboard/chart.hpp
  include/tauriel/ui/dashboard/dashboard.hpp
  include/tauriel/ui/dashboard/dashboard_page.hpp
  include/tauriel/ui/i18n/i18n_table.hpp
  include/tauriel/ui/settings/config.hpp
  include/tauriel/ui/settings/settings_page.hpp
  include/tauriel/ui/storage/storage_page.hpp
  include/tauriel/ui/widgets/card.hpp
)

set(TAURIEL_UI_SOURCES
  src/ui/apps/apps_page.cpp
  src/ui/cleaner/cleaner_page.cpp
  src/ui/dashboard/chart.cpp
  src/ui/dashboard/dashboard.cpp
  src/ui/dashboard/dashboard_page.cpp
  src/ui/i18n/i18n_table.cpp
  src/ui/settings/config.cpp
  src/ui/settings/settings_page.cpp
  src/ui/storage/storage_page.cpp
)

add_executable(tauriel
  src/main.cpp
  ${TAURIEL_BACKEND_SOURCES}
  ${TAURIEL_UI_SOURCES}
  ${TAURIEL_UI_HEADERS}
  resources/theme.qrc
)

target_include_directories(tauriel PRIVATE include)
target_link_libraries(tauriel PRIVATE Qt6::Widgets PkgConfig::SYSTEMD ${CMAKE_DL_LIBS})
target_compile_definitions(tauriel PRIVATE
  TAURIEL_VERSION="${PROJECT_VERSION}")

if(TAURIEL_BUILD_TESTS)
  find_package(GTest REQUIRED)
  enable_testing()
  set(TAURIEL_UNIT_TEST_SOURCES
    tests/unit/applications/package_manager_test.cpp
    tests/unit/applications/startup_manager_test.cpp
    tests/unit/core/host_info_test.cpp
    tests/unit/core/text_utils_test.cpp
    tests/unit/hardware/disk_health_test.cpp
    tests/unit/hardware/disk_info_test.cpp
    tests/unit/hardware/sensors_test.cpp
    tests/unit/monitoring/cpu/cpu_monitor_test.cpp
    tests/unit/monitoring/gpu/gpu_monitor_test.cpp
    tests/unit/monitoring/memory/memory_monitor_test.cpp
    tests/unit/monitoring/network/network_monitor_test.cpp
    tests/unit/monitoring/power/power_monitor_test.cpp
    tests/unit/monitoring/process/process_monitor_test.cpp
    tests/unit/monitoring/storage/storage_monitor_test.cpp
    tests/unit/services/cleaner_service_test.cpp
    tests/unit/test_helpers.hpp
  )

  add_executable(system_info_test
    ${TAURIEL_UNIT_TEST_SOURCES}
    ${TAURIEL_BACKEND_SOURCES}
  )
  target_include_directories(system_info_test PRIVATE include tests/unit)
  target_link_libraries(system_info_test PRIVATE GTest::gtest_main PkgConfig::SYSTEMD ${CMAKE_DL_LIBS})
  add_test(NAME system_info_test COMMAND system_info_test)

  add_executable(dashboard_probe
    tests/integration/dashboard_probe.cpp
    ${TAURIEL_BACKEND_SOURCES}
    ${TAURIEL_UI_SOURCES}
    ${TAURIEL_UI_HEADERS}
    resources/theme.qrc
  )
  target_include_directories(dashboard_probe PRIVATE include)
  target_link_libraries(dashboard_probe PRIVATE Qt6::Widgets PkgConfig::SYSTEMD ${CMAKE_DL_LIBS})
  target_compile_definitions(dashboard_probe PRIVATE
    TAURIEL_VERSION="${PROJECT_VERSION}")
  add_test(NAME dashboard_probe COMMAND dashboard_probe)
  set_tests_properties(dashboard_probe PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

include(GNUInstallDirs)
install(TARGETS tauriel RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/tauriel.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# Pixmaps, not hicolor 256x256: the logo is 748x748 and no resize tool
# runs at install time, so claiming a size would be a lie.
install(FILES resources/logo/tauriel_logo.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps RENAME tauriel.png)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/tauriel)