cmake_minimum_required(VERSION 3.20)
project(shopy_simd_math LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SHOPY_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" ON)

add_library(shopy_simd_math STATIC
    src/simd_dispatch.cpp
    src/kernel_scalar.cpp
    src/kernel_avx2.cpp
    src/kernel_neon.cpp
)

set_target_properties(shopy_simd_math PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(shopy_simd_math
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

set(SHOPY_STRICT_CXX_FLAGS
    -Wall
    -Wextra
    -Wpedantic
    -Werror
    -Wconversion
    -Wshadow
    -fno-exceptions
    -fno-rtti
)

target_compile_options(shopy_simd_math PRIVATE ${SHOPY_STRICT_CXX_FLAGS})

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    set_source_files_properties(src/kernel_avx2.cpp PROPERTIES
        COMPILE_OPTIONS "-mavx2;-mfma"
    )
endif()

if(SHOPY_ENABLE_SANITIZERS)
    set(SHOPY_SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_compile_options(shopy_simd_math PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(shopy_simd_math PUBLIC ${SHOPY_SAN_FLAGS})
endif()

enable_testing()

add_executable(test_simd_math
    tests/test_simd_math.cpp
    tests/test_c17_abi.c
)

target_link_libraries(test_simd_math PRIVATE shopy_simd_math m)
set_source_files_properties(tests/test_simd_math.cpp PROPERTIES
    COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic;-Werror;-Wconversion;-Wshadow"
)
set_source_files_properties(tests/test_c17_abi.c PROPERTIES
    COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic;-Werror;-Wconversion;-Wshadow;-Wstrict-prototypes"
)

if(SHOPY_ENABLE_SANITIZERS)
    target_compile_options(test_simd_math PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(test_simd_math PRIVATE ${SHOPY_SAN_FLAGS})
endif()

add_test(NAME simd_math_unit_tests COMMAND test_simd_math)

add_executable(bench_simd_math
    benchmarks/bench_simd_math.cpp
)
target_link_libraries(bench_simd_math PRIVATE shopy_simd_math m)
target_compile_options(bench_simd_math PRIVATE -Wall -Wextra -Wpedantic -Werror)
if(SHOPY_ENABLE_SANITIZERS)
    target_compile_options(bench_simd_math PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(bench_simd_math PRIVATE ${SHOPY_SAN_FLAGS})
endif()
