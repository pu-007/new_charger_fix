#pragma once
#include "config/config.hpp"
#include "file/file.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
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
    int triggers() const { return (hot ? 1 : 0) | (full ? 2 : 0); }

    void resume(int flags) {
        hot = flags & 1;
        full = flags & 2;
    }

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
    std::string root, battery, command, coolMode, stateFile;
    std::string bootId, savedPause;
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

    // 用内核启动 ID 区分服务重启和整机重启。
    void savePause(char usbFlag, bool ownCool, int flags) {
        if (stateFile.empty() || bootId.empty()) return;
        const std::string record{usbFlag, ownCool ? '1' : '0', static_cast<char>('0' + flags)};
        if (savedPause == record) return;
        const auto temp = stateFile + ".tmp";
        std::ofstream output(temp);
        output << bootId << ' ' << record;
        output.close();
        if (!output || std::rename(temp.c_str(), stateFile.c_str()) != 0)
            throw std::runtime_error("无法保存停充恢复记录");
        savedPause = record;
    }

    void pauseCharging(int flags) {
        // MediaTek current_cmd 的两个字段依次是 usb_unlimited 和 cmd_discharging。
        const auto original = readNode(command);
        if (original.size() != 3 || original[1] != ' ' ||
            (original[0] != '0' && original[0] != '1') || (original[2] != '0' && original[2] != '1'))
            throw std::runtime_error("无法读取或识别停充接口 " + command);
        if (original[2] == '1') throw std::runtime_error("其他服务已停充，保留原设置");

        // chopin 的 current_cmd 只关主充。先让快充管理器将 FCC 限为 0，
        // 再关主充，因为切换 cool_mode 也会操作 MT6360 的使能位。
        std::string previous;
        if (access(coolMode.c_str(), F_OK) == 0 || errno != ENOENT) {
            previous = readNode(coolMode);
            if (previous != "0" && previous != "1")
                throw std::runtime_error("无法确认节点原值 " + coolMode);
        }
        savePause(original[0], previous == "0", flags);
        if (previous == "0") update(coolMode, previous, "1");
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
                   std::string currentCmd = "/proc/mtk_battery_cmd/current_cmd",
                   std::string state = {})
        : root(supply), battery(root + "battery/"), command(currentCmd), coolMode(root + "main/cool_mode"),
          stateFile(state), bootId(readNode("/proc/sys/kernel/random/boot_id")) {}

    int recoverPause() {
        if (stateFile.empty() || bootId.empty()) return 0;
        std::ifstream input(stateFile);
        std::string previousBoot, record;
        if (!(input >> previousBoot >> record) || previousBoot != bootId) return 0;
        if (record.size() != 3 || (record[0] != '0' && record[0] != '1') ||
            (record[1] != '0' && record[1] != '1') ||
            record[2] < '1' || record[2] > '3') return 0;
        savedPause = record;
        if (record[1] == '1') changes.push_back({coolMode, "0", "1"});
        const std::string usb(1, record[0]);
        changes.push_back({command, usb + " 0", usb + " 1"});
        // 写入途中退出时先撤回已完成的部分，下一轮再按电量和温度判断。
        for (const auto &entry : changes) {
            if (readNode(entry.path) != entry.applied) {
                restore();
                return 0;
            }
        }
        active = Action::PauseCharging;
        return record[2] - '0';
    }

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
               "，电压(µV) " + readNode(battery + "voltage_now") + "，current_cmd=" + readNode(command) +
               "，类型=" + readNode(root + "usb/real_type") + "，cool_mode=" + readNode(coolMode) +
               "，FCC(µA)=" + readNode(battery + "fast_charge_current") +
               "，主/从泵=" + readNode(root + "bq2597x-master/charging_enabled") + "/" +
               readNode(root + "bq2597x-slave/charging_enabled") +
               "，剩余电荷(µAh)=" + readNode(battery + "charge_counter");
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
        if (changes.empty() && !savedPause.empty()) {
            if (unlink(stateFile.c_str()) != 0 && errno != ENOENT) return false;
            savedPause.clear();
        }
        return changes.empty();
    }

    bool apply(Action action, const Config &c, int flags = 0) {
        int value = 0;
        if (action == Action::Idle) value = c.idleCurrent;
        if (action == Action::Limit) value = c.current;
        if (action == Action::Off) overridden = false;
        if (overridden) {
            if (!restore()) throw std::runtime_error("等待恢复上次修改的充电节点");
            return false;
        }
        if (active == action && (action == Action::Off ? changes.empty() && savedPause.empty() : value == requested)) {
            for (const auto &entry : changes) {
                const auto observed = readNode(entry.path);
                if (observed.empty()) throw std::runtime_error("无法读回节点 " + entry.path);
                if (observed != entry.applied) {
                    const auto path = entry.path;
                    overridden = true;
                    restore();
                    throw std::runtime_error("节点值已变化 " + path);
                }
            }
            if (action == Action::PauseCharging && !savedPause.empty())
                savePause(savedPause[0], savedPause[1] == '1', flags);
            return false;
        }
        if (!restore()) throw std::runtime_error("等待恢复上次修改的充电节点");
        try {
            if (action == Action::PauseCharging) {
                pauseCharging(flags);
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
