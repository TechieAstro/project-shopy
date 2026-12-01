cmake_minimum_required(VERSION 3.20)
project(shopy_crypto_vault LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SHOPY_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" ON)

find_package(OpenSSL 3.0 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSODIUM REQUIRED IMPORTED_TARGET libsodium)

add_library(shopy_crypto_vault STATIC
    src/vault_init.c
    src/vault_ed25519.c
    src/vault_aead.c
    src/vault_kdf.c
    src/vault_merkle.c
)

set_target_properties(shopy_crypto_vault PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_include_directories(shopy_crypto_vault
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(shopy_crypto_vault
    PUBLIC
        OpenSSL::Crypto
        PkgConfig::LIBSODIUM
)

set(SHOPY_STRICT_C_FLAGS
    -Wall
    -Wextra
    -Wpedantic
    -Werror
    -Wconversion
    -Wshadow
    -Wstrict-prototypes
    -Wmissing-prototypes
    -Wcast-qual
    -Wformat=2
)

target_compile_options(shopy_crypto_vault PRIVATE ${SHOPY_STRICT_C_FLAGS})

if(SHOPY_ENABLE_SANITIZERS)
    set(SHOPY_SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_compile_options(shopy_crypto_vault PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(shopy_crypto_vault PUBLIC ${SHOPY_SAN_FLAGS})
endif()

enable_testing()

add_executable(test_crypto_vault
    tests/test_crypto_vault.c
)

target_link_libraries(test_crypto_vault
    PRIVATE
        shopy_crypto_vault
)

target_compile_options(test_crypto_vault PRIVATE ${SHOPY_STRICT_C_FLAGS})

if(SHOPY_ENABLE_SANITIZERS)
    target_compile_options(test_crypto_vault PRIVATE ${SHOPY_SAN_FLAGS})
    target_link_options(test_crypto_vault PRIVATE ${SHOPY_SAN_FLAGS})
endif()

add_test(NAME crypto_vault_unit_tests COMMAND test_crypto_vault)
