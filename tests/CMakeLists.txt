# Pure-logic unit tests only (see PLAN.md 0.3.5): AlpmWrapper remains a hard
# singleton touching real libalpm and is not covered here (a full ALPM mock
# backend is deferred to 0.5.x). HelperClient and PackageManager are tested
# against the real explorer-helper in the integration test below.
add_executable(explorer_tests
    test_alpm_wrapper.cpp
    test_app_launcher.cpp
    test_atomic_file.cpp
    test_aur_build_job.cpp
    test_aur_client.cpp
    test_aur_dependency_plan.cpp
    test_aur_pipeline_backend.cpp
    test_aur_progress.cpp
    test_aur_helper.cpp
    test_aur_rpc.cpp
    test_helper_client.cpp
    test_launch_request.cpp
    test_operation_log.cpp
    test_operation_outcome.cpp
    test_operation_progress.cpp
    test_output_tail.cpp
    test_package_commands.cpp
    test_pacman_conf.cpp
    test_pacman_conf_edit.cpp
    test_pgp_keys.cpp
    test_partial_upgrade.cpp
    test_progress_tracker.cpp
    test_reload_scheduler.cpp
    test_result_view.cpp
    test_safe_link.cpp
    test_single_instance.cpp
    test_srcinfo.cpp
    test_system_checks.cpp
    test_systemd_unit.cpp
    test_transaction_preview.cpp
)

target_link_libraries(explorer_tests PRIVATE
    core
    Catch2::Catch2WithMain
)

target_compile_options(explorer_tests PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

include(Catch)
catch_discover_tests(explorer_tests)

# explorer-helper's D-Bus-free logic (src/daemon/helper_core).
add_executable(explorer_helper_tests
    test_chaotic_aur.cpp
    test_conflict_check.cpp
    test_helper_commands.cpp
    test_helper_config.cpp
    test_keyring_setup.cpp
    test_operation_failure.cpp
    test_output_buffer.cpp
    test_pacman_output.cpp
    test_proc_scan.cpp
    test_pseudo_terminal.cpp
    test_staging.cpp
    test_stale_lock.cpp
)

target_compile_definitions(explorer_helper_tests PRIVATE
    PACMAN_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/pacman"
)

target_link_libraries(explorer_helper_tests PRIVATE
    helper_core
    Catch2::Catch2WithMain
)

target_compile_options(explorer_helper_tests PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

catch_discover_tests(explorer_helper_tests)

# End-to-end test of explorer-helper on a private session bus with a stub
# polkit and a fake pacman (see the file's header). Skipped (exit code 77)
# when run as root, where the helper refuses --session-bus.
find_program(DBUS_RUN_SESSION dbus-run-session)
if(DBUS_RUN_SESSION)
    add_executable(explorer_helper_integration_tests
        test_helper_integration.cpp
    )

    target_link_libraries(explorer_helper_integration_tests PRIVATE
        core
        Qt6::Core
        Qt6::DBus
        Catch2::Catch2
    )

    target_compile_definitions(explorer_helper_integration_tests PRIVATE
        EXPLORER_HELPER_BINARY="$<TARGET_FILE:explorer-helper>"
    )
    add_dependencies(explorer_helper_integration_tests explorer-helper)

    target_compile_options(explorer_helper_integration_tests PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )

    add_test(NAME helper_integration
        COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:explorer_helper_integration_tests>
    )
    set_tests_properties(helper_integration PROPERTIES
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
else()
    message(STATUS "dbus-run-session not found: explorer-helper integration test disabled")
endif()

# The GUI's ActionGate, on Qt's offscreen platform.
add_executable(explorer_gui_tests
    test_action_gate.cpp
)

target_link_libraries(explorer_gui_tests PRIVATE
    gui
    Catch2::Catch2WithMain
)

target_compile_options(explorer_gui_tests PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

catch_discover_tests(explorer_gui_tests
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
