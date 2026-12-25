#include "Log/log.hpp"
#include "activity/activity.hpp"
#include "power/power.hpp"
#include <chrono>
#include <csignal>
#include <sys/file.h>

using Clock = std::chrono::steady_clock;
static volatile std::sig_atomic_t stopping = 0;
static void stop(int) { stopping = 1; }

static const char *describe(Action action) {
    switch (action) {
    case Action::Suspend: return "夜间模式，暂停输入";
    case Action::Limit: return "电流模式，限制电流";
    case Action::Idle: return "闲时电流上限";
    case Action::PauseCharging: return "热点模式，已请求暂停充电";
    case Action::Off: return "已退出控制";
    }
    return "未知状态";
}

int main() {
    // service.sh 从模块目录启动。用目录锁避免重复进程同时操作充电节点。
    const int lock = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) return 2;
    std::signal(SIGTERM, stop);
    std::signal(SIGINT, stop);
    Log logger("/data/adb/bypass_charge.log");
    Power power("/sys/class/power_supply/", "/proc/mtk_battery_cmd/current_cmd", ".pause");
    Policy policy;
    policy.resume(power.recoverPause());
    if (policy.triggers()) logger.write(INFO, "已接续本次开机的停充请求");
    Config config{};
    Clock::time_point nextCheck{}, nextInfo{};
    bool game = false, plugged = false;
    std::string lastSource;
    int chargingSamples = 0;
    bool waitingForCooling = false;
    bool usingEstimate = false;
    std::string lastError;
    logger.write(INFO, "旁路供电服务已启动");
    while (!stopping && access("disable", F_OK) != 0 && access("remove", F_OK) != 0 &&
           access("module.prop", F_OK) == 0) {
        int wait = 5;
        try {
            const auto now = Clock::now();
            const auto battery = power.sample();
            if (now >= nextCheck || battery.plugged != plugged) {
                std::ifstream input("/data/adb/bypass_charge.ini");
                if (!input) throw std::runtime_error("无法打开配置文件");
                config = loadConfig(input);
                plugged = battery.plugged;
                game = config.mode != Mode::Hotspot && plugged && config.enabled && !config.always &&
                       gameInForeground(config.games);
                nextCheck = now + std::chrono::seconds(config.interval);
            }
            if (stopping) break;
            const auto action = policy.decide(config, battery, game);
            if (usingEstimate != (policy.controlLevel() != battery.capacity)) {
                usingEstimate = policy.controlLevel() != battery.capacity;
                logger.write(INFO, std::string(usingEstimate ? "显示偏高，按电量计估算控制 " : "恢复按系统电量控制 ") +
                             std::to_string(policy.controlLevel()) + "%，" + power.details(battery));
            }
            const bool changed = power.apply(action, config, policy.triggers());
            if (changed) logger.write(INFO, describe(action));
            const bool cooling = action == Action::PauseCharging && config.capacity &&
                                 policy.controlLevel() <= config.capacityOff;
            if (cooling && !waitingForCooling)
                logger.write(WARNING, "已到回充电量，等待电池降温，" + power.details(battery));
            waitingForCooling = cooling;
            const auto source = plugged ? readNode("/sys/class/power_supply/usb/real_type") : "";
            const bool newSource = source != lastSource;
            lastSource = source;
            const auto refresh = power.refreshStatus(now, changed || newSource);
            if (refresh == Power::Refresh::Sent)
                logger.write(INFO, "停充期间持续显示 Charging，已重发停充通知，" + power.details(battery));
            if (refresh == Power::Refresh::Failed)
                logger.write(WARNING, "重发停充通知失败，" + power.details(battery));
            // 此机型充入为负。滤掉插线、切换协议和电量计刷新时的瞬态读数。
            if (action != Action::PauseCharging || changed || newSource ||
                readNumber("/sys/class/power_supply/battery/current_now").value_or(0) > -100000) {
                chargingSamples = 0;
            } else if (++chargingSamples == 3) {
                logger.write(WARNING, "停充后仍持续充入，" + power.details(battery));
            }
            if (config.info && (changed || newSource || now >= nextInfo)) {
                logger.write(INFO, power.details(battery) + "，控制电量=" + std::to_string(policy.controlLevel()) + "%");
                nextInfo = now + std::chrono::seconds(config.infoInterval);
            }
            lastError.clear();
            wait = std::min(config.plugInterval, config.interval);
            if (config.info) wait = std::min(wait, config.infoInterval);
        } catch (const std::exception &e) {
            chargingSamples = 0;
            nextCheck = {};
            std::string error = e.what();
            // 一次读数失败时保留热点停充请求，下一次采样仍失败再释放。
            if (lastError.empty() && config.mode == Mode::Hotspot && policy.triggers()) {
                lastError = error;
                logger.write(WARNING, error + "，稍后重试");
                sleep(2);
                continue;
            }
            if (!power.restore()) error += "，恢复失败，将重试";
            if (error != lastError) logger.write(ERROR, error);
            lastError = error;
        }
        for (int i = 0; i < wait && !stopping; ++i) {
            sleep(1);
            if (access("disable", F_OK) == 0 || access("remove", F_OK) == 0) break;
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (power.restore()) return 0;
        sleep(1);
    }
    logger.write(ERROR, "退出时恢复充电节点失败");
    return 1;
}
