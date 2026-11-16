#pragma once
#include "AppRegistry.hpp"
#include "InstallTask.hpp"
class AppManager {
public:
  bool take_pending_install(ManifestApp *, InstallTask * = nullptr) { return false; }
  bool queue_install(const ManifestApp &, const InstallTask &) { return false; }
  bool set_install_phase(InstallPhase) { return false; }
  bool app_startable(const char *) const { return true; }
  void abort_write() {}
  bool switch_to_app(const char *, bool = false) { return false; }
};
