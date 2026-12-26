#ifndef SCRCPY_DEX_KEYMAP_LOADER_H
#define SCRCPY_DEX_KEYMAP_LOADER_H

#include "keymap_types.h"
#include <string>
#include <vector>

namespace dex_km {

std::string get_exe_dir();
std::string get_profiles_dir();
std::string get_config_path();

std::vector<std::string> list_profile_files();
bool load_profile(const std::string &path, KeyMapProfile &out);
bool save_profile(const std::string &path, const KeyMapProfile &profile);

UiConfig load_ui_config();
bool save_ui_config(const UiConfig &cfg);

} // namespace dex_km

#endif
