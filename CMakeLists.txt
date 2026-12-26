cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME stm_1)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME} Core/Src/sonar.c)

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
option(MIC_RANGE_TEST "Build 48 kHz microphone frequency-range sweep" OFF)
option(MIC_RECORD "Stream 200 ms microphone recordings over USART2" ON)
option(WATCHHAND_FMCW "Transmit 15-18 kHz FMCW while recording" ON)
option(WATCHHAND_RAW "Stream unfiltered WatchHand samples" ON)
set(MIC_STEREO_DEFAULT OFF)
if(MIC_RECORD AND (NOT WATCHHAND_FMCW OR WATCHHAND_RAW))
    set(MIC_STEREO_DEFAULT ON)
endif()
option(MIC_STEREO "Send raw interleaved left/right PCM" ${MIC_STEREO_DEFAULT})
if(MIC_STEREO)
    if(NOT MIC_RECORD OR ECHO_TENSOR OR (WATCHHAND_FMCW AND NOT WATCHHAND_RAW))
        message(FATAL_ERROR "Stereo PCM requires raw microphone recording")
    endif()
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE MIC_STEREO)
    # At 2 Mbaud each 10 ms half takes 9.6 ms on the wire.
    set_source_files_properties(Core/Src/mic_record.c PROPERTIES COMPILE_OPTIONS "-O3")
endif()
set(ECHO_TENSOR_DEFAULT OFF)
if(MIC_RECORD AND WATCHHAND_FMCW AND NOT WATCHHAND_RAW)
    set(ECHO_TENSOR_DEFAULT ON)
endif()
option(ECHO_TENSOR "Send echo tensors instead of PCM" ${ECHO_TENSOR_DEFAULT})
if(ECHO_TENSOR)
    if(NOT WATCHHAND_FMCW OR WATCHHAND_RAW OR NOT MIC_RECORD)
        message(FATAL_ERROR "EchoTensor requires filtered WatchHand recording")
    endif()
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE Core/Src/echo_tensor.c)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE ECHO_TENSOR)
    set_source_files_properties(Core/Src/echo_tensor.c PROPERTIES COMPILE_OPTIONS "-O3")
endif()
if(WATCHHAND_FMCW AND NOT MIC_RECORD)
    message(FATAL_ERROR "WATCHHAND_FMCW requires MIC_RECORD (use the WatchHand preset)")
endif()
if(MIC_RECORD)
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE Core/Src/mic_record.c)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE MIC_RECORD)
    if(WATCHHAND_FMCW)
        target_sources(${CMAKE_PROJECT_NAME} PRIVATE Core/Src/watchhand_fmcw.c)
        target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE WATCHHAND_FMCW)
        if(NOT WATCHHAND_RAW)
            target_sources(${CMAKE_PROJECT_NAME} PRIVATE Core/Src/mic_bandpass.c)
            target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE MIC_BANDPASS)
        endif()
    endif()
else()
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE Core/Src/mic.c Core/Src/audio_dsp.c)
    if(MIC_RANGE_TEST)
        target_sources(${CMAKE_PROJECT_NAME} PRIVATE
            Core/Src/mic_range_tones.c Core/Src/mic_range_serial.c)
        target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE MIC_RANGE_TEST)
    else()
        target_sources(${CMAKE_PROJECT_NAME} PRIVATE
            Core/Src/audio_serial.c Core/Src/max98357_tones.c)
    endif()
endif()

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)
