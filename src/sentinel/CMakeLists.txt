add_library(mindweave_sentinel STATIC
    crypto.cpp
    security_primitives.cpp
    sentinel_service.cpp
)
add_library(MINDWEAVE::sentinel ALIAS mindweave_sentinel)

target_include_directories(mindweave_sentinel
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_sentinel
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::org_model
)

find_package(OpenSSL QUIET)
if(OpenSSL_FOUND)
    message(STATUS "MINDWEAVE Sentinel: OpenSSL ${OPENSSL_VERSION} found - enabling AES-256-GCM / PBKDF2 / RAND_bytes")
    target_link_libraries(mindweave_sentinel PUBLIC OpenSSL::Crypto)
    target_compile_definitions(mindweave_sentinel PUBLIC MINDWEAVE_HAS_OPENSSL=1)
else()
    message(STATUS "MINDWEAVE Sentinel: OpenSSL not found - using baseline SHA-256/HMAC crypto")
endif()
