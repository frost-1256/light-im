# IBus front end: a small engine process that ibus-daemon starts. It hands
# key events to the engine's Session and shows the preedit and candidates
# with IBus's own panel. Only APIs in IBus 1.5.19 (RHEL 8) are used.
add_executable(ibus-engine-lightim lightim_ibus.cpp)
target_link_libraries(ibus-engine-lightim PRIVATE lightim_engine PkgConfig::IBUS)
lightim_static_runtime(ibus-engine-lightim)

set(LIGHTIM_IBUS_EXEC "${CMAKE_INSTALL_FULL_LIBEXECDIR}/ibus-engine-lightim")
configure_file(lightim.xml.in ${CMAKE_CURRENT_BINARY_DIR}/lightim.xml @ONLY)
install(TARGETS ibus-engine-lightim DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/lightim.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/ibus/component)

# An end-to-end test: a private ibus-daemon on a private session bus, the
# engine from this build, and a client input context that types into it.
if(LIGHTIM_BUILD_TESTS AND LIGHTIM_MOZC_DIR)
    find_program(IBUS_DAEMON ibus-daemon)
    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(IBUS_DAEMON AND DBUS_RUN_SESSION)
        add_executable(test_ibus test/test_ibus.cpp)
        target_link_libraries(test_ibus PRIVATE PkgConfig::IBUS)
        add_dependencies(test_ibus ibus-engine-lightim dictionary)
        add_test(NAME ibus
                 COMMAND ${DBUS_RUN_SESSION} -- sh ${CMAKE_CURRENT_SOURCE_DIR}/test/run.sh
                         ${IBUS_DAEMON} $<TARGET_FILE:ibus-engine-lightim>
                         $<TARGET_FILE:test_ibus> ${CMAKE_BINARY_DIR}/system.dict
                         ${CMAKE_CURRENT_BINARY_DIR}/lightim.xml)
    endif()
    # Memory and CPU of an IBus engine while it types a corpus (any engine,
    # see tools/bench/bench_ibus.sh). Not a test; run it by hand.
    add_executable(bench_ibus ${PROJECT_SOURCE_DIR}/tools/bench/bench_ibus.cpp)
    target_link_libraries(bench_ibus PRIVATE PkgConfig::IBUS)
endif()
