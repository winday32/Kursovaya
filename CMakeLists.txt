cmake_minimum_required(VERSION 3.10)
project(autosalon_server LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_BUILD_TYPE Release)

find_package(PostgreSQL REQUIRED)
find_package(OpenSSL REQUIRED)

include_directories(
    ${PostgreSQL_INCLUDE_DIRS}
    ${OPENSSL_INCLUDE_DIR}
    ${CMAKE_SOURCE_DIR}/external
)

add_executable(autosalon
    src/main.cpp
)

target_link_libraries(autosalon
    ${PostgreSQL_LIBRARIES}
    OpenSSL::SSL
    OpenSSL::Crypto
    pthread
)


