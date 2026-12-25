# Core logic: libalpm wrapper, AUR client, package operations, the
# explorer-helper D-Bus client. No Qt Widgets dependency — kept pure Qt
# Core/Network/DBus so it stays usable headlessly and
# stays a viable seam for a future ALPM mock backend (see PLAN.md 0.5.x).
add_library(core STATIC
    alpm_config.cpp
    alpm_config.h
    app_launcher.cpp
    app_launcher.h
    aur_backend.h
    aur_pipeline_backend.cpp
    aur_pipeline_backend.h
    aur_dependency_plan.cpp
    aur_dependency_plan.h
    aur_progress.cpp
    aur_progress.h
    aur_build_job.cpp
    aur_build_job.h
    alpm_wrapper.cpp
    alpm_wrapper.h
    alpm_wrapper_preview.cpp
    atomic_file.cpp
    atomic_file.h
    combined_request.h
    helper_client.cpp
    helper_client.h
    helper_dbus.h
    helper_operations.cpp
    helper_operations.h
    launch_request.cpp
    launch_request.h
    aur_helper.cpp
    aur_helper.h
    aur_rpc.cpp
    aur_rpc.h
    operation_outcome.cpp
    operation_outcome.h
    operation_failure.cpp
    operation_failure.h
    operation_log.cpp
    operation_log.h
    operation_progress.cpp
    operation_progress.h
    output_tail.cpp
    output_tail.h
    package_commands.cpp
    package_commands.h
    package_manager.cpp
    package_manager.h
    pacman_conf.cpp
    pacman_conf.h
    pacman_conf_edit.cpp
    pacman_conf_edit.h
    partial_upgrade.cpp
    partial_upgrade.h
    pgp_keys.cpp
    pgp_keys.h
    proc_scan.cpp
    proc_scan.h
    progress_tracker.cpp
    progress_tracker.h
    reload_scheduler.cpp
    reload_scheduler.h
    result_view.cpp
    result_view.h
    safe_link.cpp
    safe_link.h
    single_instance.cpp
    single_instance.h
    srcinfo.cpp
    srcinfo.h
    system_checks.cpp
    system_checks.h
    systemd_unit.cpp
    systemd_unit.h
    transaction_preview.cpp
    transaction_preview.h
)

target_include_directories(core PUBLIC ${ALPM_INCLUDE_DIRS})
target_link_directories(core PUBLIC ${ALPM_LIBRARY_DIRS})

target_link_libraries(core
    PUBLIC
        Qt6::Core
        Qt6::Network
        Qt6::DBus
        ${ALPM_LIBRARIES}
        utils
)

target_compile_options(core PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)
