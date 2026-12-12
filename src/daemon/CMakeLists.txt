# explorer-helper: the privileged D-Bus helper. Runs as root, activated on the
# system bus, asks polkit before every operation and runs pacman with argv
# only. No Qt Gui/Widgets: it must stay a small headless process.
include(GNUInstallDirs)

set(EXPLORER_HELPER_INSTALL_DIR "${CMAKE_INSTALL_LIBEXECDIR}/explorer")
set(EXPLORER_HELPER_PATH "${CMAKE_INSTALL_FULL_LIBEXECDIR}/explorer/explorer-helper")

# Logic that needs neither D-Bus nor root, shared with the unit tests.
add_library(helper_core STATIC
    chaotic_aur.cpp
    chaotic_aur.h
    conflict_check.cpp
    conflict_check.h
    helper_commands.cpp
    helper_commands.h
    helper_config.cpp
    helper_config.h
    keyring_setup.cpp
    keyring_setup.h
    keyring_refresh.cpp
    keyring_refresh.h
    output_buffer.cpp
    output_buffer.h
    pacman_output.cpp
    pacman_output.h
    pseudo_terminal.cpp
    pseudo_terminal.h
    staging.cpp
    staging.h
    stale_lock.cpp
    stale_lock.h
)

target_include_directories(helper_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(helper_core PUBLIC
    core
    Qt6::Core
)

target_compile_options(helper_core PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

add_executable(explorer-helper
    main.cpp
    helper_service.cpp
    helper_service.h
    polkit_authority.cpp
    polkit_authority.h
)

target_link_libraries(explorer-helper PRIVATE
    helper_core
    Qt6::Core
    Qt6::Concurrent
    Qt6::DBus
)

target_compile_options(explorer-helper PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

configure_file(
    ${CMAKE_SOURCE_DIR}/assets/org.arkalinuxgui.Explorer1.service.in
    ${CMAKE_CURRENT_BINARY_DIR}/org.arkalinuxgui.Explorer1.service
    @ONLY
)
configure_file(
    ${CMAKE_SOURCE_DIR}/assets/explorer-helper.service.in
    ${CMAKE_CURRENT_BINARY_DIR}/explorer-helper.service
    @ONLY
)

install(TARGETS explorer-helper
    RUNTIME DESTINATION ${EXPLORER_HELPER_INSTALL_DIR}
)
install(FILES ${CMAKE_SOURCE_DIR}/assets/org.arkalinuxgui.Explorer1.conf
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/dbus-1/system.d
)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/org.arkalinuxgui.Explorer1.service
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/dbus-1/system-services
)
install(FILES ${CMAKE_SOURCE_DIR}/assets/org.arkalinuxgui.explorer.policy
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/polkit-1/actions
)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/explorer-helper.service
    DESTINATION lib/systemd/system
)
