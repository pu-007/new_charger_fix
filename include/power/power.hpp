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

enum class Action { Off, Suspend, Limit, Idle };

class Policy {
    bool hot = false, full = false;

public:
    Action decide(const Config &c, const Battery &battery, bool game) {
        if (!c.enabled || !battery.plugged) {
            hot = full = false;
            return Action::Off;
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
        int original, applied;
    };
    std::string root, battery;
    std::vector<Change> changes;
    Action active = Action::Off;
    bool overridden = false;
    int requested = 0;

    void change(const std::string &node, int value) {
        const auto path = battery + node;
        const auto previous = readNumber(path);
        if (!previous || *previous < -1 || (node == "input_suspend" && *previous != 0 && *previous != 1))
            throw std::runtime_error("无法确认节点原值 " + path);
        // 已有的温控/充电上限优先，-1 表示驱动未设限。
        if (node != "input_suspend" && *previous >= 0) value = std::min(value, *previous);
        if (value == *previous) return;
        if (!writeNumber(path, value)) throw std::runtime_error("写入失败 " + path);
        changes.push_back({path, *previous, value});
        if (readNumber(path) != value) throw std::runtime_error("写入后读回不一致 " + path);
    }

public:
    explicit Power(std::string supply = "/sys/class/power_supply/")
        : root(supply), battery(root + "battery/") {}

    Battery sample() const {
        const auto plugged = readNumber(root + "usb/present");
        const auto temp = readNumber(battery + "temp");
        const auto capacity = readNumber(battery + "capacity");
        if (!plugged || (*plugged != 0 && *plugged != 1) || !temp || *temp < -400 || *temp > 1000 ||
            !capacity || *capacity < 0 || *capacity > 100)
            throw std::runtime_error("USB 状态、电池温度或电量读取异常");
        return {*plugged == 1, *temp / 10.0, *capacity};
    }

    std::string details(const Battery &b) const {
        return "温度 " + std::to_string(b.temperature) + " °C，电量 " + std::to_string(b.capacity) +
               "%，状态 " + readNode(battery + "status") + "，电流(µA) " + readNode(battery + "current_now") +
               "，电压(µV) " + readNode(battery + "voltage_now");
    }

    bool restore() {
        active = Action::Off;
        for (auto it = changes.begin(); it != changes.end();) {
            const auto current = readNumber(it->path);
            // 系统或其他温控服务已经接管的节点不再覆盖。
            if (!current || (*current == it->applied &&
                (!writeNumber(it->path, it->original) || readNumber(it->path) != it->original))) {
                ++it;
                continue;
            }
            it = changes.erase(it);
        }
        return changes.empty();
    }

    bool apply(Action action, const Config &c) {
        const int value = action == Action::Idle ? c.idleCurrent : c.current;
        if (action == Action::Off) overridden = false;
        if (overridden) {
            if (!restore()) throw std::runtime_error("等待恢复上次修改的充电节点");
            return false;
        }
        if (active == action && (action == Action::Off ? changes.empty() : value == requested)) {
            for (const auto &entry : changes) {
                if (readNumber(entry.path) != entry.applied) {
                    overridden = true;
                    restore();
                    throw std::runtime_error("节点值已变化 " + entry.path);
                }
            }
            return false;
        }
        if (!restore()) throw std::runtime_error("等待恢复上次修改的充电节点");
        try {
            if (action == Action::Suspend) {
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
