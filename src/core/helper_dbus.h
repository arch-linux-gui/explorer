#ifndef HELPER_DBUS_H
#define HELPER_DBUS_H

// Names shared by explorer-helper (src/daemon) and its client. The helper's
// D-Bus API is documented in src/daemon/helper_service.h.
namespace HelperDBus
{

inline constexpr char serviceName[] = "org.arkalinuxgui.Explorer1";
inline constexpr char objectPath[] = "/org/arkalinuxgui/Explorer1";
inline constexpr char interfaceName[] = "org.arkalinuxgui.Explorer1";

inline constexpr char errorNotAuthorized[] = "org.arkalinuxgui.Explorer1.Error.NotAuthorized";
inline constexpr char errorInvalidArgument[] = "org.arkalinuxgui.Explorer1.Error.InvalidArgument";
inline constexpr char errorBusy[] = "org.arkalinuxgui.Explorer1.Error.Busy";
// Something on the helper's side went wrong before an operation could start
// (for example the staging directory could not be created).
inline constexpr char errorFailed[] = "org.arkalinuxgui.Explorer1.Error.Failed";

inline constexpr char actionManagePackages[] = "org.arkalinuxgui.explorer.manage-packages";
inline constexpr char actionConfigureRepositories[] = "org.arkalinuxgui.explorer.configure-repositories";

}  // namespace HelperDBus

#endif  // HELPER_DBUS_H
