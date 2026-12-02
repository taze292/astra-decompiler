# Benchmarks use the public API and remain available without the Luau test VM.
add_executable(astra-bench dev/benchmarks/Benchmark.cpp)
target_link_libraries(astra-bench PRIVATE AstraDecompiler)

add_executable(astra-batch-bench dev/benchmarks/BatchBenchmark.cpp)
target_link_libraries(astra-batch-bench PRIVATE AstraDecompiler)

# Parity gate driver: uses an external per-release compiler (BuildMatrix.ps1), so it needs no Luau sources.
add_executable(astra-parity dev/tools/Parity.cpp)
target_link_libraries(astra-parity PRIVATE AstraDecompiler)

# Spec.hpp against every Luau release layout (dev/tests/LuauLayouts.inc); needs no Luau sources.
enable_testing()
add_executable(astra-spec-tests dev/tests/SpecTests.cpp)
target_link_libraries(astra-spec-tests PRIVATE AstraDecompiler)
target_include_directories(astra-spec-tests PRIVATE ${ASTRA_INTERNAL_INCLUDE_DIRS})
add_test(NAME Spec COMMAND astra-spec-tests)
