#include "activity/activity.hpp"
#include "power/power.hpp"
#include <cassert>
#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;

template <typename F> void expectError(F operation) {
    try {
        operation();
    } catch (const std::runtime_error &) {
        return;
    }
    assert(false && "expected an error");
}

int main() {
    std::ifstream file("MagiskModule/bypass_charge.ini");
    std::string text((std::istreambuf_iterator<char>(file)), {});
    std::istringstream defaults(text);
    auto c = loadConfig(defaults);
    assert(c.enabled && !c.idle && c.info && c.mode == Mode::Hotspot);
    Policy hotspot;
    Policy stale;
    assert(stale.decide(c, {true, 30, 91, 7867}, false) == Action::PauseCharging);
    assert(stale.decide(c, {true, 30, 91, 7867}, false) == Action::PauseCharging);
    assert(stale.decide(c, {true, 30, 91, 7867}, false) == Action::PauseCharging);
    assert(stale.controlLevel() == 83);
    assert(stale.decide(c, {true, 30, 91, 5200}, false) == Action::PauseCharging);
    assert(stale.decide(c, {true, 30, 91, 5100}, false) == Action::Off);
    assert(stale.decide(c, {true, 30, 91, 6200}, false) == Action::Off);
    assert(stale.decide(c, {true, 30, 91, 6600}, false) == Action::PauseCharging);
    assert(stale.decide(c, {true, 41, 91, 5100}, false) == Action::PauseCharging);
    assert(stale.decide(c, {true, 37, 91, 5100}, false) == Action::Off);
    assert(stale.decide(c, {false, 30, 91, 5100}, false) == Action::Off);
    assert(stale.decide(c, {true, 30, 91, 5100}, false) == Action::PauseCharging);
    assert(stale.decide(c, {true, 30, 91}, false) == Action::PauseCharging);
    assert(stale.controlLevel() == 91);
    c.always = c.idle = true; // 热点模式忽略游戏、一直开启和闲时快充。
    assert(hotspot.decide(c, {true, 35, 69}, true) == Action::Off);
    assert(hotspot.decide(c, {true, 35, 70}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 35, 56}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 35, 55}, false) == Action::Off);
    assert(hotspot.decide(c, {true, 40, 50}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 38, 50}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 37, 50}, false) == Action::Off);
    assert(hotspot.decide(c, {true, 41, 75}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 39, 55}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 39, 15}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {true, 37, 15}, false) == Action::Off);
    assert(hotspot.decide(c, {true, 35, 60}, false) == Action::Off);
    assert(hotspot.decide(c, {true, 35, 70}, false) == Action::PauseCharging);
    assert(hotspot.decide(c, {false, 41, 75}, false) == Action::Off);
    assert(hotspot.decide(c, {true, 38, 60}, false) == Action::Off);
    std::istringstream legacy("\xef\xbb\xbf" + text +
        "\r\n[闲时快充]\r\n开关状态=1\r\n快充电流=1000000000\r\n[总开关]\n旁路模式=1\n");
    auto old = loadConfig(legacy);
    assert(!old.idle && old.mode == Mode::Current);
    for (const auto *bad : {"[总开关]\n间隔时间=0", "[电池温度]\n开启温度=nan",
                            "[电池电量]\n关闭电量=95", "[总开关]\n旁路模式=1x", "[总开关]\n旁路模式=3"}) {
        std::istringstream invalid(text + "\n" + bad);
        expectError([&] { loadConfig(invalid); });
    }
    assert(foregroundPackage("topResumedActivity=ActivityRecord{abc u0 com.game/.Main t1}") == "com.game");
    assert(foregroundPackage("mCurrentFocus=Window{abc u10 com.game.pro/com.game.Main}") == "com.game.pro");
    assert(foregroundPackage("mResumedActivity: ActivityRecord{abc u0 xyz/.A}") == "xyz");
    assert(foregroundPackage("Hist #1: ActivityRecord{abc u0 old/.A}").empty());

    Policy policy;
    std::istringstream night(text + "\n[总开关]\n旁路模式=0\n[电池温度]\n开启温度=44\n关闭温度=40\n"
                                  "[电池电量]\n开启电量=90\n关闭电量=60\n");
    c = loadConfig(night);
    assert(policy.decide(c, {true, 44, 50}, false) == Action::Suspend);
    assert(policy.decide(c, {true, 41, 50}, false) == Action::Suspend);
    assert(policy.decide(c, {true, 39, 50}, false) == Action::Off);
    assert(policy.decide(c, {true, 35, 90}, false) == Action::Suspend);
    assert(policy.decide(c, {true, 35, 70}, false) == Action::Suspend);
    assert(policy.decide(c, {true, 35, 59}, false) == Action::Off);
    c.mode = Mode::Current;
    assert(policy.decide(c, {true, 35, 59}, true) == Action::Limit);
    c.always = true;
    assert(policy.decide(c, {false, 45, 99}, true) == Action::Off);
    c.enabled = false;
    assert(policy.decide(c, {true, 45, 99}, true) == Action::Off);
    c.enabled = true;
    c.always = false;
    c.idle = true;
    assert(policy.decide(c, {true, 35, 59}, false) == Action::Idle);

    char dir[] = "/tmp/bypass-test-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    const auto root = std::string(dir) + "/";
    fs::create_directory(root + "usb");
    fs::create_directory(root + "battery");
    const auto battery = root + "battery/";
    const auto input = battery + "input_suspend";
    const auto fast = battery + "fast_charge_current";
    const auto thermal = battery + "thermal_input_current";
    const auto command = root + "current_cmd";
    Power power(root, command);
    expectError([&] { power.sample(); });
    std::ofstream(battery + "temp") << 421;
    std::ofstream(battery + "capacity") << 81;
    fs::create_directory(root + "ac");
    std::ofstream(root + "ac/online") << 1;
    std::ofstream(root + "usb/online") << 0;
    assert(power.sample().plugged);
    assert(!power.sample().rawSoc);
    fs::create_directory(root + "bms");
    std::ofstream(root + "bms/model_name") << "bq27z561";
    std::ofstream(root + "bms/charge_counter") << 2826000;
    std::ofstream(root + "bms/charge_full") << 3592000;
    std::ofstream(root + "bms/capacity_raw") << 7867;
    assert(power.sample().estimatedLevel() == 83);
    std::ofstream(root + "bms/capacity_raw") << 0;
    assert(!power.sample().rawSoc);
    expectError([&] { power.apply(Action::PauseCharging, c); });
    assert(!fs::exists(input) && !fs::exists(command));
    for (const auto *bad : {"", "0", "1 2", "x 0", "0 1", "1 1", "0 0 0"}) {
        std::ofstream(command) << bad;
        expectError([&] { power.apply(Action::PauseCharging, c); });
        assert(readNode(command) == bad);
    }
    for (const std::string flag : {"0", "1"}) {
        std::ofstream(command) << flag << " 0\n";
        assert(power.apply(Action::PauseCharging, c));
        assert(readNode(command) == flag + " 1");
        assert(!power.apply(Action::PauseCharging, c));
        assert(power.apply(Action::Off, c));
        assert(readNode(command) == flag + " 0");
    }
    power.apply(Action::PauseCharging, c);
    std::ofstream(command) << "0 0";
    expectError([&] { power.apply(Action::PauseCharging, c); });
    assert(!power.apply(Action::PauseCharging, c));
    assert(readNode(command) == "0 0");
    power.apply(Action::Off, c);
    fs::create_directory(root + "main");
    const auto cool = root + "main/cool_mode";
    std::ofstream(cool) << 0;
    std::ofstream(battery + "current_now") << -3213000;
    std::ofstream(battery + "status") << "Not charging";
    assert(power.apply(Action::PauseCharging, c));
    assert(readNumber(cool) == 1 && readNode(command) == "0 1");
    const auto now = std::chrono::steady_clock::now();
    using Refresh = Power::Refresh;
    std::ofstream(fast) << 0;
    std::ofstream(battery + "status") << "Charging";
    assert(power.refreshStatus(now, false) == Refresh::Skip);
    assert(power.refreshStatus(now, false) == Refresh::Skip); // 实际仍在充入
    std::ofstream(battery + "current_now") << 140000;
    assert(power.refreshStatus(now, true) == Refresh::Skip);
    assert(power.refreshStatus(now, false) == Refresh::Skip);
    assert(power.refreshStatus(now, false) == Refresh::Sent);
    assert(power.refreshStatus(now, false) == Refresh::Skip);
    assert(power.refreshStatus(now, false) == Refresh::Skip);
    assert(readNumber(cool) == 1 && readNode(command) == "0 1");
    fs::remove(fast);
    assert(!fs::exists(input));
    assert(power.apply(Action::Off, c));
    assert(readNumber(cool) == 0 && readNode(command) == "0 0");
    std::ofstream(cool) << 1; // 系统已有的快充限制由系统释放。
    power.apply(Action::PauseCharging, c);
    assert(power.restore() && readNumber(cool) == 1);
    std::ofstream(cool) << 2;
    expectError([&] { power.apply(Action::PauseCharging, c); });
    assert(readNumber(cool) == 2 && readNode(command) == "0 0");
    std::ofstream(cool) << 0;
    power.apply(Action::PauseCharging, c);
    std::ofstream(command) << "1 0";
    expectError([&] { power.apply(Action::PauseCharging, c); });
    assert(readNumber(cool) == 0 && readNode(command) == "1 0");
    power.apply(Action::Off, c);
    const auto state = root + "pause";
    std::istringstream recoveryConfig(text);
    const auto config = loadConfig(recoveryConfig);
    {
        Power first(root, command, state);
        Policy before;
        auto action = before.decide(config, {true, 41, 71}, false);
        first.apply(action, config, before.triggers());
        action = before.decide(config, {true, 36, 65}, false);
        first.apply(action, config, before.triggers());
    }
    Power restarted(root, command, state);
    Policy after;
    after.resume(restarted.recoverPause());
    assert(after.decide(config, {true, 38, 60}, false) == Action::PauseCharging);
    assert(after.decide(config, {true, 38, 55}, false) == Action::Off);
    restarted.apply(Action::Off, config);
    assert(!fs::exists(state) && readNumber(cool) == 0 && readNode(command) == "1 0");
    restarted.apply(Action::PauseCharging, config, 2);
    std::ofstream(command) << "0 0";
    Power interrupted(root, command, state);
    assert(interrupted.recoverPause() == 0);
    assert(!fs::exists(state) && readNumber(cool) == 0 && readNode(command) == "0 0");
    std::ofstream(state) << "previous-boot 012";
    Power rebooted(root, command, state);
    assert(rebooted.recoverPause() == 0);
    std::ofstream(root + "ac/online") << 0;
    assert(!power.sample().plugged);
    std::ofstream(root + "usb/present") << 1;
    assert(power.sample().plugged);
    assert(power.sample().temperature == 42.1);
    std::ofstream(input) << 0;
    std::ofstream(fast) << 2000;
    power.apply(Action::Suspend, c);
    assert(readNumber(input) == 1);
    expectError([&] { power.apply(Action::Limit, c); }); // 第二个节点缺失
    assert(readNumber(input) == 0 && readNumber(fast) == 2000 && !fs::exists(thermal));
    std::ofstream(thermal) << -1;
    power.apply(Action::Limit, c);
    assert(readNumber(fast) == 500 && readNumber(thermal) == 500);
    std::ofstream(root + "usb/present") << 0;
    power.apply(policy.decide(c, power.sample(), true), c);
    assert(readNumber(fast) == 2000 && readNumber(thermal) == -1);
    power.apply(Action::Limit, c);
    std::ofstream(thermal) << 100;
    expectError([&] { power.apply(Action::Limit, c); });
    assert(readNumber(thermal) == 100 && readNumber(fast) == 2000);
    assert(!power.apply(Action::Limit, c));
    assert(readNumber(fast) == 2000);
    power.apply(Action::Off, c);
    power.apply(Action::Limit, c);
    assert(readNumber(thermal) == 100);
    assert(power.restore());
    fs::remove_all(root);
}
