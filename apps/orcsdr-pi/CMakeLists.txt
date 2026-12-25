cmake_minimum_required(VERSION 3.16)
project(orcsdr_pi C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Debug info in every build: the bridge is debugged on the Pi itself (gdb
# attach while it waits in rtlsdr_read_async), and a stripped binary cannot.
add_compile_options(-g -O2)

# The rtl_tcp loop, the command parser and the IQ ring are the shared files from
# the Tab5 app; they are POSIX-clean and are not copied here. The driver port is
# the only code this app owns.
set(ORCSDR_TAB5_UI "${CMAKE_CURRENT_LIST_DIR}/../orcsdr-tab5/ui" CACHE PATH "Tab5 ui/ sources shared by the Pi app")

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(RTLSDR REQUIRED IMPORTED_TARGET librtlsdr)

add_executable(orcsdr-pi
  src/main.cpp
  src/app.cpp
  src/driver.cpp
  src/server_backend.cpp
  src/web_server.cpp
  src/web_routes.cpp
  src/http_pages.cpp
  src/status.cpp
  "${ORCSDR_TAB5_UI}/rtl_tcp_protocol.cpp"
  "${ORCSDR_TAB5_UI}/rtl_tcp_server_session.cpp")
target_include_directories(orcsdr-pi PRIVATE src "${ORCSDR_TAB5_UI}")
target_link_libraries(orcsdr-pi PRIVATE PkgConfig::RTLSDR Threads::Threads)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(orcsdr-pi PRIVATE -Wall -Wextra)
endif()

install(TARGETS orcsdr-pi RUNTIME DESTINATION bin)

# The bridge: the same receiver and rtl_tcp server, driven over a line-oriented
# socket by the web server in web/ instead of by the built-in HTTP server. The web
# server spawns this and owns the UI; orcsdr-pi above keeps its own page for when
# nothing else is running.
add_executable(orcsdr-pi-bridge
  src/bridge_main.cpp
  src/bridge.cpp
  src/app.cpp
  src/driver.cpp
  src/server_backend.cpp
  src/status.cpp
  "${ORCSDR_TAB5_UI}/rtl_tcp_protocol.cpp"
  "${ORCSDR_TAB5_UI}/rtl_tcp_server_session.cpp")
target_include_directories(orcsdr-pi-bridge PRIVATE src "${ORCSDR_TAB5_UI}")
target_link_libraries(orcsdr-pi-bridge PRIVATE PkgConfig::RTLSDR Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(orcsdr-pi-bridge PRIVATE -Wall -Wextra)
endif()
install(TARGETS orcsdr-pi-bridge RUNTIME DESTINATION bin)

enable_testing()
# The protocol, the server loop and the IQ ring keep their own Tab5 host tests,
# compiled here from the same sources; the Pi's own tests are below them.
foreach(test rtl_tcp_protocol rtl_tcp_server_session rtl_tcp_iq_ring)
  add_executable(${test}_host_test
    tests/${test}_host_test.cpp
    "${ORCSDR_TAB5_UI}/rtl_tcp_protocol.cpp"
    "${ORCSDR_TAB5_UI}/rtl_tcp_server_session.cpp")
  target_include_directories(${test}_host_test PRIVATE "${ORCSDR_TAB5_UI}")
  target_link_libraries(${test}_host_test PRIVATE PkgConfig::RTLSDR Threads::Threads)
  add_test(NAME ${test} COMMAND ${test}_host_test)
endforeach()

foreach(test driver web_routes)
  add_executable(${test}_host_test
    tests/${test}_host_test.cpp
    src/app.cpp
    src/server_backend.cpp
    src/driver.cpp
    src/status.cpp
    src/web_server.cpp
    src/web_routes.cpp
    src/http_pages.cpp
    "${ORCSDR_TAB5_UI}/rtl_tcp_protocol.cpp"
    "${ORCSDR_TAB5_UI}/rtl_tcp_server_session.cpp")
  target_include_directories(${test}_host_test PRIVATE src "${ORCSDR_TAB5_UI}")
  target_link_libraries(${test}_host_test PRIVATE PkgConfig::RTLSDR Threads::Threads)
  add_test(NAME ${test} COMMAND ${test}_host_test)
endforeach()

# The bridge over its real socket, against a dongle made of code: the fake supplies
# the rtlsdr_* symbols, so librtlsdr itself is not linked.
add_executable(bridge_host_test
  tests/bridge_host_test.cpp
  tests/fake_rtlsdr.cpp
  src/bridge.cpp
  src/app.cpp
  src/server_backend.cpp
  src/driver.cpp
  src/status.cpp
  "${ORCSDR_TAB5_UI}/rtl_tcp_protocol.cpp"
  "${ORCSDR_TAB5_UI}/rtl_tcp_server_session.cpp")
target_include_directories(bridge_host_test PRIVATE src tests "${ORCSDR_TAB5_UI}" ${RTLSDR_INCLUDE_DIRS})
target_link_libraries(bridge_host_test PRIVATE Threads::Threads)
add_test(NAME bridge COMMAND bridge_host_test)
set_tests_properties(bridge PROPERTIES TIMEOUT 60)
