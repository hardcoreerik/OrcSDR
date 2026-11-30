cmake_minimum_required(VERSION 3.16)

# Reusable, hardware-independent P25 Phase I/II receive core.
# ESP-IDF discovers this directory through the application's EXTRA_COMPONENT_DIRS.
if(COMMAND idf_component_register)
    idf_component_register(
        SRCS "src/p25_decoder_core.cpp"
        INCLUDE_DIRS "include"
    )
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
    return()
endif()

project(orcsdr_p25 LANGUAGES CXX)

option(ORC_P25_STRICT "Treat P25 component warnings as errors" ON)
option(ORC_P25_SANITIZERS "Enable ASan and UBSan for P25 component tests" OFF)

add_library(orcsdr_p25 STATIC src/p25_decoder_core.cpp)
target_include_directories(orcsdr_p25 PUBLIC include)
target_compile_features(orcsdr_p25 PUBLIC cxx_std_17)

if(ORC_P25_STRICT)
    if(MSVC)
        target_compile_options(orcsdr_p25 PRIVATE /W4 /WX)
    else()
        target_compile_options(orcsdr_p25 PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endif()

if(ORC_P25_SANITIZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "P25 sanitizers require GCC or Clang")
    endif()
    target_compile_options(orcsdr_p25 PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(orcsdr_p25 PUBLIC -fsanitize=address,undefined)
endif()

enable_testing()
add_executable(orcsdr_p25_component_selfcheck tests/self_check.cpp)
target_link_libraries(orcsdr_p25_component_selfcheck PRIVATE orcsdr_p25)
if(ORC_P25_STRICT)
    if(MSVC)
        target_compile_options(orcsdr_p25_component_selfcheck PRIVATE /W4 /WX)
    else()
        target_compile_options(orcsdr_p25_component_selfcheck PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endif()
add_test(NAME orcsdr_p25_component_selfcheck COMMAND orcsdr_p25_component_selfcheck)
