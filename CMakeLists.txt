cmake_minimum_required(VERSION 3.16)
project(light-im VERSION 0.1.0 LANGUAGES CXX)

# Baseline: C++17 so that the oldest supported compilers (GCC 8 on RHEL 8)
# build it without extra toolsets. See PLAN.md "対応環境".
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)

option(LIGHTIM_BUILD_TESTS "Build the engine tests" ON)
set(LIGHTIM_FCITX5 "AUTO" CACHE STRING "Build the fcitx5 front end (ON, OFF or AUTO)")
set(LIGHTIM_IBUS "AUTO" CACHE STRING "Build the IBus front end (ON, OFF or AUTO)")
# Links libstdc++ and libgcc into the IBus engine and the tools, so that they
# need only libc (and IBus/GLib) from the OS. The fcitx5 add-on always uses
# the shared libstdc++: fcitx5 itself is C++ and already loads it, and the
# add-on passes C++ objects to it. See docs/LIGHTWEIGHT.md.
option(LIGHTIM_STATIC_RUNTIME "Link libstdc++/libgcc statically into the IBus engine and tools" OFF)
function(lightim_static_runtime target)
    if(LIGHTIM_STATIC_RUNTIME AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
    endif()
endfunction()
# system.dict goes to <prefix>/share/light-im; the engine also looks there.
set(LIGHTIM_DATADIR "${CMAKE_INSTALL_FULL_DATADIR}/light-im")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra)
endif()

# Smaller binaries at no cost in speed: only the fcitx5 add-on's factory
# (which fcitx marks for export itself) is visible outside a binary, and the
# linker drops code nothing calls. LTO made the binaries smaller still but
# the engine ran about a quarter more instructions, so it stays off.
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE)
    add_compile_options(-ffunction-sections -fdata-sections)
    add_link_options(-Wl,--gc-sections)
endif()

add_library(lightim_engine STATIC
    engine/src/romaji.cpp
    engine/src/kana.cpp
    engine/src/number.cpp
    engine/src/context_rules.cpp
    engine/src/dictionary.cpp
    engine/src/learning.cpp
    engine/src/converter.cpp
    engine/src/typo.cpp
    engine/src/session.cpp
)
target_include_directories(lightim_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine/include)
target_compile_definitions(lightim_engine PUBLIC "LIGHTIM_DATADIR=\"${LIGHTIM_DATADIR}\"")

add_executable(light-dictc tools/dictc/main.cpp)
target_link_libraries(light-dictc PRIVATE lightim_engine)

add_executable(light-cli tools/cli/main.cpp)
target_link_libraries(light-cli PRIVATE lightim_engine)
lightim_static_runtime(light-dictc)
lightim_static_runtime(light-cli)

install(TARGETS light-cli light-dictc DESTINATION ${CMAKE_INSTALL_BINDIR})

# The dictionary is built from Mozc's dictionary_oss (see scripts/fetch-mozc.sh).
set(LIGHTIM_MOZC_DIR "" CACHE PATH "Mozc src/data/dictionary_oss directory; builds system.dict when set")
if(LIGHTIM_MOZC_DIR)
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/system.dict
        COMMAND light-dictc ${LIGHTIM_MOZC_DIR} ${CMAKE_CURRENT_BINARY_DIR}/system.dict ${CMAKE_CURRENT_SOURCE_DIR}/data
        DEPENDS light-dictc ${CMAKE_CURRENT_SOURCE_DIR}/data/compounds.tsv ${CMAKE_CURRENT_SOURCE_DIR}/data/cost_adjustments.tsv
                ${CMAKE_CURRENT_SOURCE_DIR}/data/tech_terms.tsv ${CMAKE_CURRENT_SOURCE_DIR}/data/net_slang.tsv
                ${CMAKE_CURRENT_SOURCE_DIR}/data/vrchat.tsv
        COMMENT "Building system.dict from Mozc dictionary_oss"
        VERBATIM)
    add_custom_target(dictionary ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/system.dict)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/system.dict DESTINATION ${CMAKE_INSTALL_DATADIR}/light-im)
endif()
install(FILES LICENSE licenses/mozc-LICENSE.txt licenses/mozc-dictionary_oss-README.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/light-im)

if(LIGHTIM_BUILD_TESTS)
    enable_testing()
    add_executable(lightim_tests
        tests/test_main.cpp
        tests/test_romaji.cpp
        tests/test_kana.cpp
        tests/test_dictionary.cpp
        tests/test_learning.cpp
        tests/test_converter.cpp
        tests/test_session.cpp
    )
    target_link_libraries(lightim_tests PRIVATE lightim_engine)
    add_test(NAME engine COMMAND lightim_tests)
    if(LIGHTIM_MOZC_DIR)
        add_test(NAME real_dictionary COMMAND lightim_tests --dict ${CMAKE_CURRENT_BINARY_DIR}/system.dict)
    endif()
endif()

if(NOT LIGHTIM_FCITX5 STREQUAL "OFF")
    if(LIGHTIM_FCITX5 STREQUAL "ON")
        find_package(Fcitx5Core 5.0.0 REQUIRED)
    else()
        find_package(Fcitx5Core 5.0.0 QUIET)
    endif()
    if(Fcitx5Core_FOUND)
        add_subdirectory(frontends/fcitx5)
    endif()
endif()

if(NOT LIGHTIM_IBUS STREQUAL "OFF" AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/frontends/ibus/CMakeLists.txt)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        if(LIGHTIM_IBUS STREQUAL "ON")
            pkg_check_modules(IBUS REQUIRED IMPORTED_TARGET ibus-1.0>=1.5)
        else()
            pkg_check_modules(IBUS QUIET IMPORTED_TARGET ibus-1.0>=1.5)
        endif()
    endif()
    if(IBUS_FOUND)
        add_subdirectory(frontends/ibus)
    endif()
endif()
