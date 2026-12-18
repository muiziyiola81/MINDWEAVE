add_library(mindweave_network STATIC
    secure_transport.cpp
    tls_transport.cpp
)
add_library(MINDWEAVE::network ALIAS mindweave_network)

target_include_directories(mindweave_network
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mindweave_network
    PUBLIC
        MINDWEAVE::core
        MINDWEAVE::sentinel
)

find_package(OpenSSL QUIET)
if(OpenSSL_FOUND)
    message(STATUS "MINDWEAVE Network: OpenSSL ${OPENSSL_VERSION} found - enabling TLS 1.2/1.3 mTLS socket transport")
    target_link_libraries(mindweave_network PUBLIC OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(mindweave_network PUBLIC MINDWEAVE_HAS_OPENSSL=1)
else()
    message(STATUS "MINDWEAVE Network: OpenSSL not found - TLS socket transport unavailable")
endif()
