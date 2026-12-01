add_executable(test_basic test_basic.cpp)
target_link_libraries(test_basic PRIVATE meng)
add_test(NAME test_basic COMMAND test_basic)

add_executable(test_cpp test_cpp.cpp)
target_link_libraries(test_cpp PRIVATE meng)
add_test(NAME test_cpp COMMAND test_cpp)

add_executable(test_legacy test.cpp)
target_link_libraries(test_legacy PRIVATE meng)
if(MENG_ENABLE_PROFILER)
    target_link_libraries(test_legacy PRIVATE profiler)
    target_compile_definitions(test_legacy PRIVATE MENG_ENABLE_PROFILER)
endif()
add_test(NAME test_legacy COMMAND test_legacy)

find_package(Threads REQUIRED)
add_executable(test_stability test_stability.cpp)
target_link_libraries(test_stability PRIVATE meng Threads::Threads)
add_test(NAME test_stability COMMAND test_stability)

add_executable(test_c_smoke test_c_smoke.c)
target_link_libraries(test_c_smoke PRIVATE meng)
set_target_properties(test_c_smoke PROPERTIES LINKER_LANGUAGE CXX)
add_test(NAME test_c_smoke COMMAND test_c_smoke)

add_executable(test_overflow_child test_overflow_child.c)
target_link_libraries(test_overflow_child PRIVATE meng)
set_target_properties(test_overflow_child PROPERTIES LINKER_LANGUAGE CXX)

add_executable(test_hardening test_hardening.cpp)
target_link_libraries(test_hardening PRIVATE meng Threads::Threads)
add_dependencies(test_hardening test_overflow_child)
add_test(NAME test_hardening COMMAND test_hardening "$<TARGET_FILE:test_overflow_child>")

if(MENG_BUILD_BENCHMARKS)
    add_executable(benchmark benchmark.cpp)
    target_link_libraries(benchmark PRIVATE meng)
endif()

# Set output directory to bin/ in build folder
set_target_properties(test_basic test_cpp test_legacy test_stability test_c_smoke test_overflow_child test_hardening
    PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
if(MENG_BUILD_BENCHMARKS)
    set_target_properties(benchmark
        PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )
endif()

set_tests_properties(test_basic test_cpp test_legacy test_stability test_c_smoke test_hardening
    PROPERTIES
    TIMEOUT 120
)
