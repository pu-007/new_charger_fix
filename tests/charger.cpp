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
    assert(c.enabled && !c.idle && !c.info && c.mode == Mode::Night);
    std::istringstream legacy("\xef\xbb\xbf" + text +
        "\r\n[闲时快充]\r\n开关状态=1\r\n快充电流=1000000000\r\n[总开关]\n旁路模式=1\n");
    auto old = loadConfig(legacy);
    assert(!old.idle && old.mode == Mode::Current);
    for (const auto *bad : {"[总开关]\n间隔时间=0", "[电池温度]\n开启温度=nan",
                            "[电池电量]\n关闭电量=95", "[总开关]\n旁路模式=1x"}) {
        std::istringstream invalid(text + "\n" + bad);
        expectError([&] { loadConfig(invalid); });
    }
    assert(foregroundPackage("topResumedActivity=ActivityRecord{abc u0 com.game/.Main t1}") == "com.game");
    assert(foregroundPackage("mCurrentFocus=Window{abc u10 com.game.pro/com.game.Main}") == "com.game.pro");
    assert(foregroundPackage("mResumedActivity: ActivityRecord{abc u0 xyz/.A}") == "xyz");
    assert(foregroundPackage("Hist #1: ActivityRecord{abc u0 old/.A}").empty());

    Policy policy;
    c.capacity = c.temperature = true;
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
    Power power(root);
    expectError([&] { power.sample(); });
    std::ofstream(root + "usb/present") << 1;
    std::ofstream(battery + "temp") << 421;
    std::ofstream(battery + "capacity") << 81;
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
