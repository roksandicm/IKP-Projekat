cmake_minimum_required(VERSION 3.20)
project(IKPProjekat LANGUAGES CXX)
if(NOT WIN32)
    message(FATAL_ERROR "This project uses Windows threads and Winsock.")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_library(ikp_common src/protocol.cpp src/network.cpp src/topology.cpp src/console.cpp)
target_include_directories(ikp_common PUBLIC include)
target_compile_definitions(ikp_common PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0600)
target_link_libraries(ikp_common PUBLIC ws2_32)
if(MSVC)
    # Classic CRT functions (fopen, strtok, strcpy) are used deliberately with explicit bounds checks.
    target_compile_definitions(ikp_common PUBLIC _CRT_SECURE_NO_WARNINGS)
endif()

# ---- Student 1 ----
add_library(ikp_student1 src/outbound_queue.cpp src/transport.cpp src/routing.cpp)
target_link_libraries(ikp_student1 PUBLIC ikp_common)
add_executable(data_source src/data_source.cpp)
target_link_libraries(data_source PRIVATE ikp_common)
add_executable(student1_tests tests/student1_tests.cpp)
target_link_libraries(student1_tests PRIVATE ikp_student1)

# ---- Student 2 ----
add_library(ikp_student2
    src/thread_pool.cpp src/query_table.cpp src/child_state_table.cpp src/aggregator_node.cpp
    src/turnout_history.cpp src/station.cpp)
target_link_libraries(ikp_student2 PUBLIC ikp_student1)
add_executable(aggregator src/aggregator.cpp)
target_link_libraries(aggregator PRIVATE ikp_student2)
add_executable(data_destination src/data_destination.cpp)
target_link_libraries(data_destination PRIVATE ikp_student2)
add_executable(student2_tests tests/student2_tests.cpp)
target_link_libraries(student2_tests PRIVATE ikp_student2)
add_executable(integration_tests tests/integration_tests.cpp)
target_link_libraries(integration_tests PRIVATE ikp_student2)

foreach(target ikp_common ikp_student1 ikp_student2 data_source data_destination aggregator student1_tests student2_tests integration_tests)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

# ---- Visual Studio: F5 starts the whole network ----
if(CMAKE_GENERATOR MATCHES "Visual Studio")
    add_custom_target(demo ALL SOURCES scripts/demo.ps1)
    add_dependencies(demo data_source data_destination aggregator)
    set_target_properties(demo PROPERTIES
        VS_DEBUGGER_COMMAND "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe"
        VS_DEBUGGER_COMMAND_ARGUMENTS "-NoProfile -ExecutionPolicy Bypass -File \"${CMAKE_CURRENT_SOURCE_DIR}/scripts/demo.ps1\" -Bin \"${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>\""
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT demo)
endif()

enable_testing()
add_test(NAME student1 COMMAND student1_tests "${CMAKE_CURRENT_SOURCE_DIR}/config/example.topology" "$<TARGET_FILE:data_source>")
set_tests_properties(student1 PROPERTIES TIMEOUT 120)
add_test(NAME student2 COMMAND student2_tests "${CMAKE_CURRENT_SOURCE_DIR}/config/example.topology")
set_tests_properties(student2 PROPERTIES TIMEOUT 120)
add_test(NAME integration COMMAND integration_tests)
set_tests_properties(integration PROPERTIES TIMEOUT 120)
