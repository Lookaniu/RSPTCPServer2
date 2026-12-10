cmake_minimum_required(VERSION 3.5...4.5)
project(rsptcpsrv2 VERSION 0.0.3)

find_package(Threads REQUIRED)
find_package(spdlog CONFIG REQUIRED)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR})
find_package(LibSDRplay)

if (NOT LIBSDRPLAY_FOUND)
    message(FATAL_ERROR "SDRPlay development files not found...")
endif ()
message(STATUS "LIBSDRPLAY_INCLUDE_DIRS - ${LIBSDRPLAY_INCLUDE_DIRS}")
message(STATUS "LIBSDRPLAY_LIBRARIES - ${LIBSDRPLAY_LIBRARIES}")

set(CMAKE_BUILD_TYPE Release)

set(SOURCE_FILES src/rsptcpsrv2.cpp src/application.cpp src/client_session.cpp src/command_handler.cpp src/dummy_receiver.cpp src/iq_sample_queue.cpp src/network_server.cpp src/receiver_discovery.cpp src/rsp1_receiver.cpp src/rsp2_receiver.cpp src/rspdxr2_receiver.cpp src/api_handler.cpp src/logger.cpp src/rsp_tcp.c src/rsp_frame_protocol.cpp)

set(THREADS_PREFER_PTHREAD_FLAG ON)
set(CMAKE_C_FLAGS "-Wall -O3 -march=native")
set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -ggdb")

add_definitions(-D_GNU_SOURCE)

include_directories(${LIBSDRPLAY_INCLUDE_DIRS})
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src)

add_executable(rsptcpsrv2 ${SOURCE_FILES} )
target_compile_features(rsptcpsrv2 PRIVATE cxx_std_17)
target_link_libraries(rsptcpsrv2 ${LIBSDRPLAY_LIBRARIES} Threads::Threads spdlog::spdlog)
add_executable(rsptcp_test_client client/rsptcp_test_client.cpp)
find_package(Curses REQUIRED)
find_path(PORTAUDIO_INCLUDE_DIR portaudio.h)
find_library(PORTAUDIO_LIBRARY NAMES portaudio)
if (NOT PORTAUDIO_INCLUDE_DIR OR NOT PORTAUDIO_LIBRARY)
    message(FATAL_ERROR "PortAudio development files not found...")
endif ()
add_executable(rsptcp_tui_tuner client/rsptcp_tui_tuner.cpp src/rsp_frame_protocol.cpp)
target_include_directories(rsptcp_tui_tuner PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CURSES_INCLUDE_DIRS}
    ${CURSES_INCLUDE_DIR}
    ${PORTAUDIO_INCLUDE_DIR})
target_compile_features(rsptcp_tui_tuner PRIVATE cxx_std_17)
target_link_libraries(rsptcp_tui_tuner PRIVATE
    ${CURSES_LIBRARIES}
    ${PORTAUDIO_LIBRARY}
    Threads::Threads)
install(TARGETS rsptcpsrv2 DESTINATION bin)

include(CTest)
if (BUILD_TESTING)
    add_executable(client_session_health_test
        tests/client_session_health_test.cpp
        src/client_session.cpp
        src/command_handler.cpp
        src/iq_sample_queue.cpp
        src/logger.cpp)
    target_sources(client_session_health_test PRIVATE src/rsp_frame_protocol.cpp)
    target_compile_features(client_session_health_test PRIVATE cxx_std_17)
    target_link_libraries(client_session_health_test Threads::Threads spdlog::spdlog)
    add_test(NAME client_session_health_test COMMAND client_session_health_test)

    add_executable(rsp_frame_protocol_test
        tests/rsp_frame_protocol_test.cpp
        src/rsp_frame_protocol.cpp)
    target_include_directories(rsp_frame_protocol_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME rsp_frame_protocol_test COMMAND rsp_frame_protocol_test)
endif ()

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_VENDOR "Lookaniu")
set(CPACK_PACKAGE_CONTACT "Lookaniu (lukasz.arndt@gmail.com)")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "TCP IQ server for SDRPlay devices")
set(CPACK_PACKAGE_DESCRIPTION_FILE ${CMAKE_CURRENT_SOURCE_DIR}/README.md)
set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_STRIP_FILES true)
set(CPACK_PACKAGE_EXECUTABLES rsptcpsrv2)

include(CPack)
