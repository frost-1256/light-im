# fcitx5 front end: an addon module that hands key events to the engine's
# Session and shows its preedit and candidates with fcitx5's own panel.
add_library(lightim MODULE lightim.cpp)
set_target_properties(lightim PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
target_link_libraries(lightim PRIVATE lightim_engine Fcitx5::Core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE)
    target_link_options(lightim PRIVATE -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/lightim.map)
    set_property(TARGET lightim APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/lightim.map)
endif()

configure_file(lightim-addon.conf.in ${CMAKE_CURRENT_BINARY_DIR}/lightim-addon.conf @ONLY)
# Fcitx5Utils says where fcitx5 looks for addons (for example
# /usr/lib64/fcitx5 on RHEL) when installing to fcitx5's own prefix.
if(NOT FCITX_INSTALL_ADDONDIR)
    set(FCITX_INSTALL_ADDONDIR ${CMAKE_INSTALL_FULL_LIBDIR}/fcitx5)
endif()
if(NOT FCITX_INSTALL_PKGDATADIR)
    set(FCITX_INSTALL_PKGDATADIR ${CMAKE_INSTALL_FULL_DATADIR}/fcitx5)
endif()
install(TARGETS lightim DESTINATION ${FCITX_INSTALL_ADDONDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/lightim-addon.conf
        DESTINATION ${FCITX_INSTALL_PKGDATADIR}/addon RENAME lightim.conf)
install(FILES lightim.conf DESTINATION ${FCITX_INSTALL_PKGDATADIR}/inputmethod)

# An end-to-end test that runs fcitx5 in-process with its test front end and
# types into light-im. Needs the dictionary and fcitx5's testing addons.
if(LIGHTIM_BUILD_TESTS AND LIGHTIM_MOZC_DIR)
    find_package(Fcitx5ModuleTestFrontend QUIET)
    if(TARGET Fcitx5::Module::TestFrontend)
        file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/test/addon ${CMAKE_CURRENT_BINARY_DIR}/test/inputmethod)
        configure_file(lightim-addon.conf.in ${CMAKE_CURRENT_BINARY_DIR}/test/addon/lightim.conf @ONLY)
        configure_file(lightim.conf ${CMAKE_CURRENT_BINARY_DIR}/test/inputmethod/lightim.conf COPYONLY)
        add_executable(test_fcitx5 test/test_fcitx5.cpp)
        target_link_libraries(test_fcitx5 PRIVATE Fcitx5::Core Fcitx5::Module::TestFrontend)
        target_compile_definitions(test_fcitx5 PRIVATE
            "TESTING_BINARY_DIR=\"${CMAKE_CURRENT_BINARY_DIR}\""
            "LIGHTIM_TEST_DICT=\"${CMAKE_BINARY_DIR}/system.dict\"")
        add_dependencies(test_fcitx5 lightim dictionary)
        add_test(NAME fcitx5 COMMAND test_fcitx5)
    endif()
endif()

# Memory, start-up and per-key timing of an fcitx5 addon (light-im or any
# other input method), with fcitx5 run in-process. See docs/LIGHTWEIGHT.md.
find_package(Fcitx5ModuleTestFrontend QUIET)
if(TARGET Fcitx5::Module::TestFrontend)
    add_executable(bench_fcitx5 ${PROJECT_SOURCE_DIR}/tools/bench/bench_fcitx5.cpp)
    target_link_libraries(bench_fcitx5 PRIVATE Fcitx5::Core Fcitx5::Module::TestFrontend)
endif()
