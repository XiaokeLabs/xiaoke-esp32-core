#pragma once

#include "manifest_parser.h"

class AppManager;
namespace lan_install {
bool sync();
void stop();
const char *address();
const char *pin();
bool queued();
bool run(AppManager *manager, ManifestApp &app);
}
