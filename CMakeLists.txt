cmake_minimum_required(VERSION 3.22)
project(client_mod LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-include stdlib.h)

# Headers only: the preloader itself is already inside LeviLauncher.
set(PRELOADER_ANDROID_ROOT
    "${CMAKE_CURRENT_LIST_DIR}/third_party/preloader-android"
    CACHE PATH "Checkout of LiteLDev/preloader-android")

if(NOT EXISTS "${PRELOADER_ANDROID_ROOT}/include/pl/Mod.hpp")
    message(FATAL_ERROR "Missing ${PRELOADER_ANDROID_ROOT}/include/pl/Mod.hpp")
endif()

include(FetchContent)
FetchContent_Declare(fmt
    GIT_REPOSITORY https://github.com/fmtlib/fmt.git
    GIT_TAG 11.2.0)
set(FMT_DOC OFF CACHE BOOL "" FORCE)
set(FMT_TEST OFF CACHE BOOL "" FORCE)
set(FMT_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(fmt)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out")

find_library(LL_LOG_LIB log)

add_library(client_mod SHARED src/ClientMod.cpp)
set_target_properties(client_mod PROPERTIES OUTPUT_NAME "client_mod")
target_include_directories(client_mod PRIVATE "${PRELOADER_ANDROID_ROOT}/include")
target_link_libraries(client_mod PRIVATE fmt::fmt ${LL_LOG_LIB})
target_compile_options(client_mod PRIVATE
    -fvisibility=hidden -fvisibility-inlines-hidden)
# pl::modmenu / pl::input / pl::memory symbols come from LeviLauncher at runtime.
target_link_options(client_mod PRIVATE -Wl,--unresolved-symbols=ignore-all)
