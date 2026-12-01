cmake_minimum_required(VERSION 3.20)
project(shopy_edge_cv LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SHOPY_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" ON)

if(NOT TARGET shopy_crypto_vault)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../crypto_vault ${CMAKE_CURRENT_BINARY_DIR}/crypto_vault)
endif()

add_library(shopy_edge_cv STATIC
    src/h264_ring_buffer.cpp
    src/rtsp_h264_depacketizer.cpp
    src/int8_motion_detector.cpp
    src/till_correlator.cpp
    src/odpc_clip_vault.cpp
    src/edge_cv_pipeline.cpp
)

set_target_properties(shopy_edge_cv PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(shopy_edge_cv
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(shopy_edge_cv
    PUBLIC
        shopy_crypto_vault
)

set(SHOPY_ECV_CXX_FLAGS
    -Wall
    -Wextra
    -Wpedantic
    -Werror
    -Wconversion
    -Wshadow
    -pthread
)

target_compile_options(shopy_edge_cv PRIVATE ${SHOPY_ECV_CXX_FLAGS})

if(SHOPY_ENABLE_SANITIZERS)
    set(SHOPY_SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_compile_options(shopy_edge_cv PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(shopy_edge_cv PUBLIC ${SHOPY_SAN_FLAGS})
endif()

enable_testing()

add_executable(test_edge_cv
    tests/test_edge_cv.cpp
)

target_link_libraries(test_edge_cv
    PRIVATE
        shopy_edge_cv
        pthread
)

target_compile_options(test_edge_cv PRIVATE ${SHOPY_ECV_CXX_FLAGS})

if(SHOPY_ENABLE_SANITIZERS)
    target_compile_options(test_edge_cv PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(test_edge_cv PRIVATE ${SHOPY_SAN_FLAGS})
endif()

add_test(NAME edge_cv_unit_tests COMMAND test_edge_cv)
