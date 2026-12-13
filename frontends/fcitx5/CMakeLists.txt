# fcitx5 front end: an addon module that hands key events to the engine's
# Session and shows its preedit and candidates with fcitx5's own panel.
add_library(lightim MODULE lightim.cpp)
set_target_properties(lightim PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
target_link_libraries(lightim PRIVATE lightim_engine Fcitx5::Core)

configure_file(lightim-addon.conf.in ${CMAKE_CURRENT_BINARY_DIR}/lightim-addon.conf @ONLY)
install(TARGETS lightim DESTINATION ${CMAKE_INSTALL_LIBDIR}/fcitx5)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/lightim-addon.conf
        DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/addon RENAME lightim.conf)
install(FILES lightim.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/inputmethod)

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
