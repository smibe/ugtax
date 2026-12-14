cmake_minimum_required(VERSION 3.20)

project(ugtax_eric_adapter LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "The ERiC adapter currently supports Windows only.")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Build the ERiC adapter for 64-bit Windows (x64).")
endif()

set(ERIC_SDK_ROOT "" CACHE PATH "Root of the extracted ERiC Windows x64 SDK")

if(NOT EXISTS "\${ERIC_SDK_ROOT}/include/ericapi.h")
    message(FATAL_ERROR
        "Could not find ericapi.h. Set ERIC_SDK_ROOT to the SDK's Windows-x86_64 directory.")
endif()

add_library(ugtax_eric_adapter SHARED
    eric_adapter.cpp
)

target_include_directories(ugtax_eric_adapter PRIVATE
    "\${ERIC_SDK_ROOT}/include"
)

target_compile_features(ugtax_eric_adapter PRIVATE cxx_std_17)

target_compile_definitions(ugtax_eric_adapter PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UGTAX_ERIC_ADAPTER_BUILD
)

if(MSVC)
    target_compile_options(ugtax_eric_adapter PRIVATE
        /W4
        /permissive-
        /EHsc
    )
endif()

set_target_properties(ugtax_eric_adapter PROPERTIES
    OUTPUT_NAME "ugtax_eric_adapter"
    CXX_EXTENSIONS OFF
)
