cmake_minimum_required(VERSION 3.16)
project(text_renderer)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

find_package(Freetype REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)
find_package(ICU REQUIRED COMPONENTS uc i18n)

find_library(HARFBUZZ_ICU_LIB 
    NAMES harfbuzz-icu
    PATHS ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib
    REQUIRED
)

# Adding Raylib
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE) # don't build the supplied examples
set(BUILD_GAMES    OFF CACHE BOOL "" FORCE) # don't build the supplied example games

FetchContent_Declare(
    raylib
    GIT_REPOSITORY "https://github.com/raysan5/raylib.git"
    GIT_TAG "master"
    GIT_PROGRESS TRUE
)

FetchContent_MakeAvailable(raylib)

# --- Your executable ---
add_executable(text_renderer src/main.c src/output_windows.c src/usc_impl.c)

target_link_libraries(text_renderer PRIVATE
    Freetype::Freetype
    harfbuzz::harfbuzz
    ${HARFBUZZ_ICU_LIB}

    raylib
    
    ICU::uc
    ICU::i18n
)
