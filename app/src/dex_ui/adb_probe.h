#ifndef SCRCPY_DEX_ADB_PROBE_H
#define SCRCPY_DEX_ADB_PROBE_H

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace dex_ui {

struct AdbDeviceEntry {
    std::string serial;
    std::string model;
    std::string android_ver;
    std::string manufacturer;
    int sdk_int = 0;
    bool is_wifi = false;
    bool has_root = false;
};

struct DevicePropCache {
    std::string android_ver;
    std::string manufacturer;
    int sdk_int = 0;
    bool has_root = false;
};

bool is_valid_serial(const std::string &s);
bool is_valid_wifi_addr(const std::string &addr);
bool is_valid_pair_code(const std::string &code);
bool is_wifi_serial(const std::string &serial);

void trim_crlf(std::string &s);
void trim_ws(std::string &s);

std::string run_adb_argv(const std::vector<std::string> &args,
                         uint32_t timeout_ms = 3000,
                         const std::atomic<bool> *cancel = nullptr);

std::vector<AdbDeviceEntry> probe_adb_devices(
    std::unordered_map<std::string, DevicePropCache> &prop_cache,
    bool recheck_root,
    const std::atomic<bool> *cancel = nullptr);

std::string parse_foreground_package(const std::string &dumpsys_output);
std::string probe_foreground_package(const std::string &serial,
                                     const std::atomic<bool> *cancel = nullptr);

} // namespace dex_ui

#endif
