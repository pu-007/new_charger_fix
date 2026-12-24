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
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) return 1;
    std::signal(SIGTERM, stop);
    std::signal(SIGINT, stop);
    Log logger("/data/adb/bypass_charge.log");
    Power power;
    Policy policy;
    Config config{};
    Clock::time_point nextCheck{}, nextInfo{};
    bool game = false, plugged = false;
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
            if (power.apply(action, config)) logger.write(INFO, describe(action));
            if (config.info && now >= nextInfo) {
                logger.write(INFO, power.details(battery));
                nextInfo = now + std::chrono::seconds(config.infoInterval);
            }
            lastError.clear();
            wait = std::min(config.plugInterval, config.interval);
            if (config.info) wait = std::min(wait, config.infoInterval);
        } catch (const std::exception &e) {
            policy = {};
            nextCheck = {};
            std::string error = e.what();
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
