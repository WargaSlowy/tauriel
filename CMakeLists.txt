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

add_compile_options(
  $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:-Wall>
  $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:-Wextra>
  $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:-Wpedantic>
)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(tauriel
  src/main.cpp
  src/dashboard/dashboard.cpp
  src/dashboard/system_info.cpp
)

target_include_directories(tauriel PRIVATE include)
target_link_libraries(tauriel PRIVATE Qt6::Widgets)


