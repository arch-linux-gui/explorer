# Pure-logic unit tests only (see PLAN.md 0.3.5): AlpmWrapper/PackageManager
# remain hard singletons touching real libalpm/pkexec and are not covered
# here. A full ALPM mock backend is deferred to 0.5.x.
add_executable(explorer_tests
    test_alpm_wrapper.cpp
    test_atomic_file.cpp
    test_aur_build_job.cpp
    test_aur_client.cpp
    test_aur_dependency_plan.cpp
    test_aur_helper.cpp
    test_aur_rpc.cpp
    test_operation_outcome.cpp
    test_output_tail.cpp
    test_package_commands.cpp
    test_pacman_conf.cpp
    test_pacman_conf_edit.cpp
    test_partial_upgrade.cpp
    test_progress_parser.cpp
    test_safe_link.cpp
    test_srcinfo.cpp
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
    test_helper_commands.cpp
    test_helper_config.cpp
    test_output_buffer.cpp
    test_proc_scan.cpp
    test_staging.cpp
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
