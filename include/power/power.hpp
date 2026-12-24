#pragma once
#include "config/config.hpp"
#include "file/file.hpp"
#include <algorithm>
#include <stdexcept>
#include <vector>

struct Battery {
    bool plugged;
    double temperature;
    int capacity;
};

enum class Action { Off, Suspend, Limit, Idle, PauseCharging };

class Policy {
    bool hot = false, full = false;

public:
    Action decide(const Config &c, const Battery &battery, bool game) {
        if (!c.enabled || !battery.plugged) {
            hot = full = false;
            return Action::Off;
        }
        if (c.mode == Mode::Hotspot) {
            // 固定热点只看供电、电量和温度。达到下限即解除对应条件。
            hot = c.temperature && (hot ? battery.temperature > c.tempOff : battery.temperature >= c.tempOn);
            full = c.capacity && (full ? battery.capacity > c.capacityOff : battery.capacity >= c.capacityOn);
            return hot || full ? Action::PauseCharging : Action::Off;
        }
        // 温度和电量独立记录，退出游戏后保留仍在回差范围内的触发条件。
        hot = c.temperature && battery.temperature >= (hot ? c.tempOff : c.tempOn);
        full = c.capacity && battery.capacity >= (full ? c.capacityOff : c.capacityOn);
        if (c.always || game || hot || full)
            return c.mode == Mode::Night ? Action::Suspend : Action::Limit;
        if (c.idle && battery.temperature < c.idleTemp && battery.capacity < c.idleCapacity)
            return Action::Idle;
        return Action::Off;
    }
};

class Power {
    struct Change {
        std::string path;
        std::string original, applied;
    };
    std::string root, battery, command;
    std::vector<Change> changes;
    Action active = Action::Off;
    bool overridden = false;
    int requested = 0;

    void update(const std::string &path, const std::string &previous, const std::string &value) {
        if (value == previous) return;
        if (!writeNode(path, value)) throw std::runtime_error("写入失败 " + path);
        changes.push_back({path, previous, value});
        if (readNode(path) != value) throw std::runtime_error("写入后读回不一致 " + path);
    }

    void pauseCharging() {
        // MediaTek current_cmd 的两个字段依次是 usb_unlimited 和 cmd_discharging。
        const auto original = readNode(command);
        if (original.size() != 3 || original[1] != ' ' ||
            (original[0] != '0' && original[0] != '1') || (original[2] != '0' && original[2] != '1'))
            throw std::runtime_error("无法读取或识别停充接口 " + command);
        if (original[2] == '1') throw std::runtime_error("其他服务已停充，保留原设置");
        auto paused = original;
        paused[2] = '1';
        update(command, original, paused);
    }

    void change(const std::string &node, int value) {
        const auto path = battery + node;
        const auto previous = readNumber(path);
        if (!previous || *previous < -1 || (node == "input_suspend" && *previous != 0 && *previous != 1))
            throw std::runtime_error("无法确认节点原值 " + path);
        // 已有的温控/充电上限优先，-1 表示驱动未设限。
        if (node != "input_suspend" && *previous >= 0) value = std::min(value, *previous);
        update(path, std::to_string(*previous), std::to_string(value));
    }

public:
    explicit Power(std::string supply = "/sys/class/power_supply/",
                   std::string currentCmd = "/proc/mtk_battery_cmd/current_cmd")
        : root(supply), battery(root + "battery/"), command(currentCmd) {}

    Battery sample() const {
        // MIUI 可能将墙充识别为 AC，此时 usb/online 为 0。
        bool plugged = false, known = false;
        for (const char *source : {"usb/present", "usb/online", "ac/online"}) {
            const auto state = readNumber(root + source);
            if (!state || (*state != 0 && *state != 1)) continue;
            known = true;
            if (*state == 1) {
                plugged = true;
                break;
            }
        }
        const auto temp = readNumber(battery + "temp");
        const auto capacity = readNumber(battery + "capacity");
        if (!known || !temp || *temp < -400 || *temp > 1000 ||
            !capacity || *capacity < 0 || *capacity > 100)
            throw std::runtime_error("外部供电、电池温度或电量读取异常");
        return {plugged, *temp / 10.0, *capacity};
    }

    std::string details(const Battery &b) const {
        return std::string(b.plugged ? "已接电" : "未接电") + "，温度 " + std::to_string(b.temperature) +
               " °C，电量 " + std::to_string(b.capacity) +
               "%，状态 " + readNode(battery + "status") + "，电流(µA) " + readNode(battery + "current_now") +
               "，电压(µV) " + readNode(battery + "voltage_now") + "，current_cmd=" + readNode(command);
    }

    bool restore() {
        active = Action::Off;
        for (auto it = changes.begin(); it != changes.end();) {
            const auto current = readNode(it->path);
            // 系统或其他温控服务已经接管的节点不再覆盖。
            if (current.empty() || (current == it->applied &&
                (!writeNode(it->path, it->original) || readNode(it->path) != it->original))) {
                ++it;
                continue;
            }
            it = changes.erase(it);
        }
        return changes.empty();
    }

    bool apply(Action action, const Config &c) {
        int value = 0;
        if (action == Action::Idle) value = c.idleCurrent;
        if (action == Action::Limit) value = c.current;
        if (action == Action::Off) overridden = false;
        if (overridden) {
            if (!restore()) throw std::runtime_error("等待恢复上次修改的充电节点");
            return false;
        }
        if (active == action && (action == Action::Off ? changes.empty() : value == requested)) {
            for (const auto &entry : changes) {
                if (readNode(entry.path) != entry.applied) {
                    const auto path = entry.path;
                    overridden = true;
                    restore();
                    throw std::runtime_error("节点值已变化 " + path);
                }
            }
            return false;
        }
        if (!restore()) throw std::runtime_error("等待恢复上次修改的充电节点");
        try {
            if (action == Action::PauseCharging) {
                pauseCharging();
            } else if (action == Action::Suspend) {
                change("input_suspend", 1);
            } else if (action == Action::Limit || action == Action::Idle) {
                change("fast_charge_current", value);
                change("thermal_input_current", value);
            }
        } catch (...) {
            restore();
            throw;
        }
        active = action;
        requested = value;
        return true;
    }
};
