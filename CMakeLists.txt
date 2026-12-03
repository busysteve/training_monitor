cmake_minimum_required(VERSION 3.16)

project(training_monitor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(monitor_lib
  src/parse.cpp
  src/series.cpp
  src/render.cpp
)
target_include_directories(monitor_lib PUBLIC src)
target_compile_options(monitor_lib PRIVATE -Wall -Wextra -Wpedantic)

add_executable(training_monitor src/main.cpp src/term.cpp)
target_link_libraries(training_monitor PRIVATE monitor_lib)
target_compile_options(training_monitor PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_executable(training_monitor_tests tests/test_monitor.cpp)
target_link_libraries(training_monitor_tests PRIVATE monitor_lib)
target_compile_options(training_monitor_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME monitor COMMAND training_monitor_tests)
