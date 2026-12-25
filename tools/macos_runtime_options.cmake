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
    # Deferred, so RECOMP_DIR is port/CMakeLists.txt's final value (after -D, -U,
    # cache, and project includes). The request and interpreter come from a global
    # property set below, which directory-scope variables cannot shadow.
    get_property(_python GLOBAL PROPERTY _motorstorm_host_python)
    if(_python)
        execute_process(
            COMMAND "${_python}" -c
                "import sys\nsys.path.insert(0, sys.argv[1])\nfrom ppu_lifter import HEADER_PREAMBLE\nsys.exit(not open(sys.argv[2]).read().startswith(HEADER_PREAMBLE))"
                "${PS3RECOMP_DIR}/tools" "${RECOMP_DIR}/ppu_recomp.h"
            RESULT_VARIABLE _recomp_preamble_rc)
        if(NOT _recomp_preamble_rc EQUAL 0)
            message(FATAL_ERROR "${RECOMP_DIR}/ppu_recomp.h predates ${PS3RECOMP_DIR}/tools/ppu_lifter.py (check exit: ${_recomp_preamble_rc}). Re-lift: PS3RECOMP_DIR=\"${PS3RECOMP_DIR}\" sh tools/analyze_game.sh --macos")
        endif()
    endif()
endfunction()

# tools/build_macos_1080p60.sh asks for the lift check (#81): the env var on
# its cmake call, or the cache entry it leaves for later regenerations. Read the
# request and find the host python3 here, inside project() and before
# port/CMakeLists.txt's find_package(Python3) can load package code.
if(NOT "$ENV{_MOTORSTORM_CHECK_RECOMP_PREAMBLE}" STREQUAL "" OR "$CACHE{MOTORSTORM_CHECK_RECOMP_PREAMBLE}")
    unset(_motorstorm_host_python)  # a preset value or entry would skip the search
    unset(_motorstorm_host_python CACHE)
    find_program(_motorstorm_host_python NAMES python3 NO_CACHE NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH PATHS ENV PATH)
    if(NOT _motorstorm_host_python)
        message(FATAL_ERROR "No python3 on PATH for the RECOMP_DIR lift check")
    endif()
    set_property(GLOBAL PROPERTY _motorstorm_host_python "${_motorstorm_host_python}")
endif()

# The runtime target is created later by the pinned project's add_subdirectory.
cmake_language(DEFER CALL motorstorm_macos_runtime_options)
