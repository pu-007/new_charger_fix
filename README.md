# 旁路供电模块 · chopin

本项目基于 [神墨的 new_charger](https://github.com/SMlc666/new_charger)，目标设备为 Redmi Note 10 Pro 国行版（chopin）。程序根据 USB 连接、前台游戏、电量和温度控制内核充电节点。具体供电路径由充电芯片和内核决定。请在接电后观察电池电流和电量变化，确认设备的实际行为。

## 安装与升级

从本仓库 Actions 的成功构建下载 bypassCharger-arm64，解压外层归档，在支持 Magisk 模块格式的管理器中安装里面的 `module.zip`，重启生效。程序面向 ARM64、Android 8.0 及以上，静态链接 C++ 运行库，支持 4 KiB 和 16 KiB 页面。实际兼容性取决于管理器的 service.sh 支持、内核节点及其访问权限。

- 配置位于 `/data/adb/bypass_charge.ini`，保存后自动重新加载。升级和卸载时保留用户配置，模块目录中的同名文件提供默认值。
- 日志位于 `/data/adb/bypass_charge.log`。开启「电池信息」可记录温度、电量、电压、电流和充电状态。
- 首次安装按「游戏」列表中的完整前台包名触发。切换为其他应用后，在下次前台检查时重新评估温度和电量条件。
- 只有接入 USB 且总开关开启时才控制充电。温度和电量各自达到开启值时触发，低于对应关闭值时解除。任一触发条件仍成立时继续控制。

## 模式与内核接口

保留 v6 程序实际使用的编号，旧版配置注释将两种模式标反了。

| 旁路模式 | 控制节点 | 效果 |
| --- | --- | --- |
| 0 夜间模式 | input_suspend | 写入 1，部分内核会断开充电输入，可能造成插电时仍然耗电 |
| 1 电流模式 | fast_charge_current、thermal_input_current | 在驱动当前上限内限制电流，配置使用节点原始单位 |

程序读取 `/sys/class/power_supply/usb/present` 和 `/sys/class/power_supply/battery/` 下的 temp、capacity 与对应控制节点。温度按 0.1 °C 读取。检查节点失败时记录错误并尝试恢复已修改的值。遇到系统接管时保留系统新值，等待本次触发结束。拔线、关闭总开关、禁用模块或正常停止服务时恢复本次修改前的值。

闲时快充默认关闭。启用后只设定闲时电流上限，保留更低的系统限制。旧版默认电流 1000000000 会使这项功能停用。先确认内核单位再调整，切勿照搬其他设备的数值。

## 编译和测试

在 Linux 上准备 Android NDK、xmake、zip 和支持 C++17 的主机编译器。本地构建使用 NDK r28c。将 ANDROID_NDK_HOME 设为 NDK 目录后执行以下命令。

~~~sh
git clone https://github.com/pu-007/new_charger_fix.git
cd new_charger_fix
c++ -std=c++17 -Wall -Wextra -Iinclude tests/charger.cpp -o /tmp/charger-test
/tmp/charger-test
xmake f -a arm64-v8a -m release -p android --ndk="$ANDROID_NDK_HOME" --ndk_sdkver=26
xmake build -r module
~~~

安装包生成在 `build/android/arm64-v8a/release/module.zip`。主机测试使用临时目录模拟充电节点，覆盖触发、退出、旧版配置及写入失败回滚。
