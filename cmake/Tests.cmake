option(ASTRA_BUILD_TESTS "Build compiler/VM round-trip tests and fixture compiler" ON)
if(NOT ASTRA_BUILD_TESTS)
    return()
endif()
if(NOT ASTRA_HAVE_LUAU)
    message(WARNING "ASTRA_LUAU_DIR (${ASTRA_LUAU_DIR}) is not a Luau checkout; compiler/VM tests and corpus tools are skipped. See docs/BUILDING.md.")
    return()
endif()

set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${ASTRA_LUAU_DIR}" "luau" EXCLUDE_FROM_ALL)
enable_testing()

set(ASTRA_TEST_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dev/tests")

# API probes for dev/tests/LuauCompat.hpp; plain text checks work on every release layout.
file(GLOB_RECURSE ASTRA_LUAU_HEADERS "${ASTRA_LUAU_DIR}/Compiler/include/*.h" "${ASTRA_LUAU_DIR}/Bytecode/include/*.h")
set(ASTRA_LUAU_HAS_BYTECODE_ENCODER 0)
foreach(Header ${ASTRA_LUAU_HEADERS})
    file(STRINGS "${Header}" Match REGEX "class BytecodeEncoder")
    if(Match)
        set(ASTRA_LUAU_HAS_BYTECODE_ENCODER 1)
    endif()
endforeach()
file(GLOB_RECURSE ASTRA_LUAU_FLAG_SOURCES "${ASTRA_LUAU_DIR}/Compiler/src/*.cpp" "${ASTRA_LUAU_DIR}/Bytecode/src/*.cpp")
set(ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG 0)
foreach(Source ${ASTRA_LUAU_FLAG_SOURCES})
    file(STRINGS "${Source}" Match REGEX "LUAU_FASTFLAGVARIABLE[(]LuauEmitCallFeedback")
    if(Match)
        set(ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG 1)
    endif()
endforeach()
message(STATUS "Luau API: BytecodeEncoder=${ASTRA_LUAU_HAS_BYTECODE_ENCODER} LuauEmitCallFeedback=${ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG}")

function(astra_add_vm_test Target Source Name)
    add_executable(${Target} "${ASTRA_TEST_DIRECTORY}/${Source}")
    target_link_libraries(${Target} PRIVATE AstraDecompiler Luau.Compiler Luau.VM)
    target_include_directories(${Target} PRIVATE
        ${ASTRA_INTERNAL_INCLUDE_DIRS}
        "${ASTRA_LUAU_DIR}/Common/include")
    target_compile_definitions(${Target} PRIVATE
        ASTRA_LUAU_HAS_BYTECODE_ENCODER=${ASTRA_LUAU_HAS_BYTECODE_ENCODER}
        ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG=${ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG})
    add_test(NAME ${Name} COMMAND ${Target})
endfunction()

astra_add_vm_test(astra-tests Tests.cpp RoundTrip)
target_compile_definitions(astra-tests PRIVATE ASTRA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

astra_add_vm_test(astra-pipeline-tests PipelineTests.cpp Pipeline)
astra_add_vm_test(astra-control-flow-tests ControlFlowStress.cpp ControlFlowStress)
set_tests_properties(ControlFlowStress PROPERTIES TIMEOUT 120)

astra_add_vm_test(astra-inline-recovery-tests InlineRecoveryTests.cpp InlineRecovery)
set_tests_properties(InlineRecovery PROPERTIES TIMEOUT 30)

astra_add_vm_test(astra-core-validation-tests CoreValidationTests.cpp CoreValidation)
set_tests_properties(CoreValidation PROPERTIES TIMEOUT 30)

add_executable(astra-compile dev/tools/Compile.cpp)
target_link_libraries(astra-compile PRIVATE Luau.Compiler Luau.VM)

# Decompiles a bytecode corpus, recompiles every result, and compares chunk structure.
add_executable(astra-corpus dev/tools/Corpus.cpp)
target_link_libraries(astra-corpus PRIVATE AstraDecompiler Luau.Compiler)
target_include_directories(astra-corpus PRIVATE ${ASTRA_INTERNAL_INCLUDE_DIRS} "${ASTRA_LUAU_DIR}/Common/include")

if(WIN32)
    find_program(ASTRA_POWERSHELL NAMES pwsh powershell)
    if(ASTRA_POWERSHELL)
        add_test(NAME WebSocketBridge COMMAND "${ASTRA_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
            -File "${ASTRA_TEST_DIRECTORY}/WebSocket.ps1"
            -Executable $<TARGET_FILE:astra> -Compiler $<TARGET_FILE:astra-compile>
            -WorkDirectory "${CMAKE_CURRENT_BINARY_DIR}/WebSocketTests")
        set_tests_properties(WebSocketBridge PROPERTIES TIMEOUT 60)

        add_test(NAME BatchCLI COMMAND "${ASTRA_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
            -File "${ASTRA_TEST_DIRECTORY}/Batch.ps1"
            -Executable $<TARGET_FILE:astra> -Compiler $<TARGET_FILE:astra-compile>
            -WorkDirectory "${CMAKE_CURRENT_BINARY_DIR}/BatchTests")
        set_tests_properties(BatchCLI PROPERTIES TIMEOUT 60)
    endif()
endif()

# Parity gate canonical form (dev/tools/Canon.hpp).
astra_add_vm_test(astra-canon-tests CanonTests.cpp Canon)
target_include_directories(astra-canon-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/dev/tools")
