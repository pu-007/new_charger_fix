#pragma once
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

using Ini = std::map<std::string, std::map<std::string, std::string>>;

enum class Mode { Night = 0, Current = 1, Hotspot = 2 };

struct Config {
    bool enabled, always, temperature, capacity, idle, info;
    Mode mode;
    int interval, plugInterval, infoInterval, current, idleCurrent;
    int capacityOn, capacityOff, idleCapacity;
    double tempOn, tempOff, idleTemp;
    std::set<std::string> games;
};

inline std::string trim(const std::string &s) {
    const auto first = s.find_first_not_of(" \r\n\t");
    if (first == std::string::npos) return {};
    return s.substr(first, s.find_last_not_of(" \r\n\t") - first + 1);
}

inline Ini parseIni(std::istream &input) {
    Ini ini;
    std::string line, section;
    while (std::getline(input, line)) {
        if (line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
        line = trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty() || line.find("＃") == 0) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const auto equal = line.find('=');
        if (equal == std::string::npos || section.empty()) throw std::runtime_error("配置行格式错误");
        ini[section][trim(line.substr(0, equal))] = trim(line.substr(equal + 1));
    }
    if (input.bad()) throw std::runtime_error("配置读取失败");
    return ini;
}

inline Config loadConfig(std::istream &input) {
    auto ini = parseIni(input);
    auto number = [&](const char *section, const char *key, double low, double high, bool integer = true) {
        const auto &value = ini[section][key];
        char *end = nullptr;
        const double n = std::strtod(value.c_str(), &end);
        if (value.empty() || end != value.data() + value.size() || !std::isfinite(n) ||
            n < low || n > high || (integer && std::trunc(n) != n)) {
            throw std::runtime_error(std::string("配置无效 [") + section + "] " + key);
        }
        return n;
    };
    Config c{};
    c.enabled = number("总开关", "开启旁路供电", 0, 1);
    c.always = number("总开关", "一直开启旁路供电", 0, 1);
    const int mode = number("总开关", "旁路模式", 0, 2);
    c.mode = static_cast<Mode>(mode);
    c.interval = number("总开关", "间隔时间", 1, 3600);
    c.plugInterval = number("总开关", "插拔间隔", 1, 60);
    c.current = number("总开关", "电流", 0, 6000000);
    c.info = number("电池信息", "总开关", 0, 1);
    c.infoInterval = number("电池信息", "间隔时间", 1, 86400);
    c.temperature = number("电池温度", "开关状态", 0, 1);
    c.tempOn = number("电池温度", "开启温度", -40, 100, false);
    c.tempOff = number("电池温度", "关闭温度", -40, 100, false);
    c.capacity = number("电池电量", "开关状态", 0, 1);
    c.capacityOn = number("电池电量", "开启电量", 1, 100);
    c.capacityOff = number("电池电量", "关闭电量", 0, 99);
    if (c.tempOff >= c.tempOn || c.capacityOff >= c.capacityOn)
        throw std::runtime_error("关闭阈值必须低于开启阈值");
    c.idle = number("闲时快充", "开关状态", 0, 1);
    c.idleCapacity = number("闲时快充", "关闭电量", 0, 100);
    c.idleTemp = number("闲时快充", "关闭温度", -40, 100, false);
    // v6 的默认值远超有效范围，兼容旧配置时仅停用该项。
    if (ini["闲时快充"]["快充电流"] == "1000000000") c.idle = false;
    if (c.idle) c.idleCurrent = number("闲时快充", "快充电流", 1, 6000000);
    for (const auto &item : ini["游戏"]) {
        if (!item.second.empty()) c.games.insert(item.second);
    }
    return c;
}
