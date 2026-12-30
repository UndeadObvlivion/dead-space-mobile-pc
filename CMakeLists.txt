cmake_minimum_required(VERSION 3.16)
project(deadspace_port CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# dynarmic: 32-bit ARM JIT (only the A32 frontend is needed)
set(DYNARMIC_FRONTENDS "A32" CACHE STRING "" FORCE)
set(DYNARMIC_USE_BUNDLED_EXTERNALS ON CACHE BOOL "" FORCE)
set(DYNARMIC_TESTS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
add_subdirectory(external/dynarmic EXCLUDE_FROM_ALL)

find_package(SDL2 REQUIRED)
find_package(OpenGL REQUIRED)
find_package(ZLIB REQUIRED)

add_executable(deadspace
    src/main.cpp
    src/log.cpp
    src/apk.cpp
    src/app_icon.cpp
    src/settings.cpp
    src/crash.cpp
    src/sbin.cpp
    src/game_fixes.cpp
    src/game_patches.cpp
    src/input.cpp
    src/devmode.cpp
    src/guard.cpp
    src/objects.cpp
    src/interact.cpp
    src/lights.cpp
    src/texpack.cpp
    src/texture_codec.cpp
    src/debugview.cpp
    src/console.cpp
    src/menu_nav.cpp
    src/new_game.cpp
    src/sound.cpp
    src/updater.cpp
    src/menu_screens.cpp
    src/kinesis.cpp
    src/ripper.cpp
    src/pad_icons.cpp
    src/render/native.cpp
    src/guest_util.cpp
    src/memory.cpp
    src/cpu.cpp
    src/elf_loader.cpp
    src/hle/hle.cpp
    src/hle/timing.cpp
    src/physics_fixes.cpp
    src/safe_file.cpp
    src/sound_links.cpp
    src/hle/libc.cpp
    src/hle/stdio.cpp
    src/hle/printf.cpp
    src/hle/pthread.cpp
    src/hle/android.cpp
    src/hle/gles.cpp
    src/jni/jni.cpp
    src/jni/java_classes.cpp
)
target_include_directories(deadspace PRIVATE src)
# CHANGELOG.md goes into the program: the main menu shows it
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS CHANGELOG.md)
file(READ CHANGELOG.md CHANGELOG_TEXT)
configure_file(src/changelog_text.h.in ${CMAKE_BINARY_DIR}/generated/changelog_text.h @ONLY)
# ... and so do the pictures of controller buttons
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/pad_icons.png)
file(READ src/pad_icons.png PAD_ICONS_HEX HEX)
string(REGEX REPLACE "(..)" "0x\\1," PAD_ICONS_BYTES "${PAD_ICONS_HEX}")
configure_file(src/pad_icons_png.h.in ${CMAKE_BINARY_DIR}/generated/pad_icons_png.h @ONLY)
target_include_directories(deadspace PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(deadspace PRIVATE dynarmic OpenGL::GL)
if (WIN32)
    enable_language(RC)
    target_sources(deadspace PRIVATE src/deadspace.rc)  # name and version under Properties > Details
    # fully static: the exe runs without any MSYS2 DLLs next to it
    target_link_libraries(deadspace PRIVATE SDL2::SDL2-static z ws2_32 winmm dbghelp winhttp bcrypt shell32)
    target_link_options(deadspace PRIVATE -static)
else()
    target_link_libraries(deadspace PRIVATE SDL2::SDL2 ZLIB::ZLIB pthread dl)
endif()

# (the resource compiler does not report what it includes: without this, the version in the file details stays old)
set_source_files_properties(src/deadspace.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h;${CMAKE_CURRENT_SOURCE_DIR}/src/deadspace.ico")
