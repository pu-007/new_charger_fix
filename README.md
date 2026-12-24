# 旁路供电模块 · chopin

本项目基于 [神墨的 new_charger](https://github.com/SMlc666/new_charger)，目标设备为 Redmi Note 10 Pro 国行版（chopin）。v7.1 新装默认使用固定热点模式，适合长期接电、熄屏共享网络的设备。

## 固定热点模式

模式 2 在每次接电后按电池状态工作，独立于热点开关、前台应用、一直开启和闲时快充。默认每 10 秒采样一次，电量达到 70% 或电池温度达到 40 °C 时请求停充。电量限制在降到 55% 时解除，温度限制在回落到 37 °C 时解除。两个条件都解除后才释放停充请求。若停充后电量稳定在 70% 附近，模块会保持该状态。重连或重启后重新判断上限。

使用 [小米 chopin 公开驱动](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/chopin-r-oss/drivers/power/supply/mediatek/charger/mtk_charger.c#L4239-L4286) 的 `current_cmd` 协议，保持第一列 USB 限制标志，第二列从 0 改为 1 请求停充，释放时恢复原值。若已有停充请求、节点不可用或格式异常，记录错误并停止本次操作。该模式不写 input_suspend、功率路径或充电电流。

MIUI 14.0.8.0 国行版和 Hua 4.19 启动镜像中都能找到相关接口字符串。实机需要 root、支持模块服务的管理器及读写权限。安装后带热点负载观察日志。第二列为 1 时，结合半小时到一小时的电量变化和电池电流确认供电效果。插电后若持续掉电并反复回充，说明当前组合仍在消耗电池。接口回读成功只能证明驱动接受了请求。

## 安装与升级

从本仓库 Actions 的成功构建下载 bypassCharger-arm64，解压外层归档，在支持 Magisk 模块格式的管理器中安装里面的 `module.zip`，重启生效。程序面向 ARM64、Android 8.0 及以上，静态链接 C++ 运行库，支持 4 KiB 和 16 KiB 页面。实际兼容性取决于管理器的 service.sh 支持、内核节点及其访问权限。

- 配置位于 `/data/adb/bypass_charge.ini`，保存后自动重新加载。升级和卸载时保留用户配置，模块目录中的同名文件提供默认值。
- 从旧版升级后要启用热点模式，可用模块内的 `bypass_charge.ini` 覆盖上述配置，或手动设置旁路模式为 2 并开启电量和温度控制。希望保留更多停电续航时，可将「电池电量」的开启电量改成 80，关闭电量改成 60。
- 日志位于 `/data/adb/bypass_charge.log`。默认每 5 分钟记录一次温度、电量、电压、电流、充电状态和停充节点值。约 1 MiB 时轮换，保留上一份为 `.log.1`。
- 模式 0、1 沿用旧版逻辑，按前台游戏完整包名、一直开启、温度或电量触发，低于对应关闭值时解除该项限制。

## 模式与内核接口

保留 v6 程序实际使用的编号，旧版配置注释将两种模式标反了。

| 旁路模式 | 控制节点 | 效果 |
| --- | --- | --- |
| 0 夜间模式 | input_suspend | 写入 1，部分内核会断开充电输入，可能造成插电时仍然耗电 |
| 1 电流模式 | fast_charge_current、thermal_input_current | 在驱动当前上限内限制电流，配置使用节点原始单位 |
| 2 固定热点 | /proc/mtk_battery_cmd/current_cmd | 按电量和温度暂停电池充电 |

程序读取 `/sys/class/power_supply/` 下的 usb/present、usb/online 和 ac/online 判断是否接电，读取 battery/temp 和 battery/capacity 判断电池状态。温度按 0.1 °C 读取。检查节点失败时记录错误并尝试恢复已修改的值。遇到系统接管时保留系统新值，等待本次触发结束。拔线、关闭总开关、禁用模块或正常停止服务时恢复本次修改前的值。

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
