# Explicit macOS build fixes layered over the immutable source baseline.
# Loaded by CMAKE_PROJECT_MotorStormRecomp_INCLUDE, after project() enables C.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "MotorStorm's macOS runtime options require Apple Clang on macOS")
endif()

function(motorstorm_macos_runtime_options)
    # Large tentative C definitions otherwise become common symbols, which
    # Darwin's linker over-aligns to 32 KB before clamping them to 16 KB.
    # Ordinary BSS definitions preserve declared alignments without clamping.
    # Match the previous fix: runtime C only, not generated game/SPU arithmetic.
    target_compile_options(ps3recomp_runtime PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:-fno-common>")
    # tools/build_macos_1080p60.sh sets this so the header CMake actually uses
    # (after -D, -U, cache, and project includes) carries the current lifter
    # preamble (#81). Deferred, so RECOMP_DIR is port/CMakeLists.txt's final value.
    if(MOTORSTORM_CHECK_RECOMP_PREAMBLE)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        execute_process(
            COMMAND "${Python3_EXECUTABLE}" -c
                "import sys\nsys.path.insert(0, sys.argv[1])\nfrom ppu_lifter import HEADER_PREAMBLE\nsys.exit(not open(sys.argv[2]).read().startswith(HEADER_PREAMBLE))"
                "${PS3RECOMP_DIR}/tools" "${RECOMP_DIR}/ppu_recomp.h"
            RESULT_VARIABLE _recomp_preamble_rc)
        if(NOT _recomp_preamble_rc EQUAL 0)
            message(FATAL_ERROR "${RECOMP_DIR}/ppu_recomp.h predates ${PS3RECOMP_DIR}/tools/ppu_lifter.py (check exit: ${_recomp_preamble_rc}). Re-lift: sh tools/analyze_game.sh && python3 tools/lift_motorstorm_audio.py")
        endif()
    endif()
endfunction()

# The runtime target is created later by the pinned project's add_subdirectory.
cmake_language(DEFER CALL motorstorm_macos_runtime_options)
