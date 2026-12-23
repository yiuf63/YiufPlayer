#include "utils/ui_settings.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <mutex>

#include "utils/app_paths.hpp"
#include "utils/atomic_file.hpp"

namespace muvik {

namespace {
std::once_flag g_load_once;
std::mutex g_mutex;
std::map<std::string, std::string> g_cache;
bool g_loaded = false;

void loadLocked() {
    if (g_loaded) return;
    g_loaded = true;
    std::ifstream in(UISettings::filePath());
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        g_cache[line.substr(0, eq)] = line.substr(eq + 1);
    }
}
} // namespace

void UISettings::reload() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_cache.clear();
    g_loaded = false;
    loadLocked();
}

std::string UISettings::filePath() {
    return AppPaths::configFile("ui_settings.dat");
}

UISettings& UISettings::instance() {
    static UISettings inst;
    std::call_once(g_load_once, []() {
        std::lock_guard<std::mutex> lock(g_mutex);
        loadLocked();
    });
    return inst;
}

std::string UISettings::get(const std::string& key,
                            const std::string& default_value) {
    std::lock_guard<std::mutex> lock(g_mutex);
    loadLocked();
    const auto it = g_cache.find(key);
    return it == g_cache.end() ? default_value : it->second;
}

void UISettings::flushLocked() {
    AppPaths::ensureDir(AppPaths::configDir());
    std::string out = "# Yiuf Player UI 设置\n";
    for (const auto& kv : g_cache) {
        out += kv.first;
        out += '=';
        out += kv.second;
        out += '\n';
    }
    atomicWriteFile(filePath(), out);
}

void UISettings::set(const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> lock(g_mutex);
    loadLocked();
    g_cache[key] = value;
    flushLocked();
}

int UISettings::getInt(const std::string& key, int default_value) {
    const std::string s = get(key);
    if (s.empty()) return default_value;
    try { return std::stoi(s); } catch (...) { return default_value; }
}

void UISettings::setInt(const std::string& key, int value) {
    set(key, std::to_string(value));
}

float UISettings::getFloat(const std::string& key, float default_value) {
    const std::string s = get(key);
    if (s.empty()) return default_value;
    try { return std::stof(s); } catch (...) { return default_value; }
}

void UISettings::setFloat(const std::string& key, float value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4g", value);
    set(key, buf);
}

bool UISettings::getBool(const std::string& key, bool default_value) {
    const std::string s = get(key);
    if (s.empty()) return default_value;
    return s == "1" || s == "true" || s == "yes";
}

void UISettings::setBool(const std::string& key, bool value) {
    set(key, value ? "1" : "0");
}

} // namespace muvik
