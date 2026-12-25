# Redmi Note 10 Pro 常插电 5G 无线热点方案与旁路供电模块

我把国行 Redmi Note 10 Pro（chopin）接上电源，用广电 5G 上网，再通过 2.4 GHz Wi-Fi 给电脑和智能插座共享网络。选机位和设置热点可以直接在 MIUI 上完成。需要长期插电时，可在有 root 权限的手机上安装旁路供电模块，按电量和温度控制充电。

## 无线热点怎么摆

在床侧离地约 2 m 的支架上，**竖放时手机收到的 5G 信号明显更强**。竖放时 SS-RSRP 为 −88 dBm（n41），横放时为 −100 dBm（n28）。两次驻留的频段和小区都不同，换个位置还要实测。磁吸圆环在这次测试中影响很小，我会优先调整高度和朝向，再到电脑和智能插座所在的位置检查 Wi-Fi 覆盖。[固定热点调试指南与实测照片](HOTSPOT.md#床侧高处竖放和横放对比)

## 固定热点模式

旁路供电模块基于 [神墨的 new_charger](https://github.com/SMlc666/new_charger)。v7.3 新装默认使用固定热点模式（模式 2），无线热点需要在系统设置里开启。[安装与升级](#安装与升级)

可以配合 [HotspotGate](https://github.com/pu-007/HotspotGate) 管理热点、查看连接设备、广电 SIM 信号和流量。也可以在手机与管理设备上登录同一个 Tailscale 网络，通过手机的 Tailscale IP 加后台端口访问，例如 `http://100.x.y.z:8080`。两端需要在线且路由可达；`gate.lan` 仅在热点局域网解析，Tailscale 访问请用 Tailscale IP。旁路供电模块负责按电量和温度控制充电，不负责启动热点或配置 Tailscale。

模式 2 在每次接电后按电池状态工作，独立于热点开关、前台应用、一直开启和闲时快充。默认每 10 秒采样一次，电量达到 70% 或电池温度达到 40 °C 时请求停充。电量限制在降到 55% 时解除，温度限制在回落到 37 °C 时解除。两个条件都解除后才释放停充请求。若停充后电量稳定在 70% 附近，模块会保持该状态。重连或重启后重新判断上限。

在 MIUI 14.0.8.0 和 Hua 4.19.325 上，单独写入 `current_cmd` 后曾出现系统显示 Not charging，电池仍以约 3.2 A 充入的情况。v7.2 先将 `main/cool_mode` 设为 1，请求快充管理器将电池充电电流上限（FCC）降至 0，再保留 `current_cmd` 第一列并将第二列改为 1，暂停主充。释放时按相同顺序恢复本模块修改过的节点。缺少 `cool_mode` 的内核仅请求主充停充。已有主充停充请求或节点格式异常时记录错误。[小米快充控制](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/chopin-r-oss/drivers/power/supply/mediatek/charger/mtk_chg_type_det.c#L825-L842) · [MTK 主充控制](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/chopin-r-oss/drivers/power/supply/mediatek/charger/mtk_charger.c#L4243-L4286)

在电量达到停充阈值时接上充电头，保持热点负载 10～15 分钟。查看日志中协议稳定后的 `current_cmd=0 1`（或 `1 1`）、`cool_mode=1`、FCC 为 0、主/从泵为 0/0，并对比多次电池电流与剩余电荷。此机型充入时电流为负，停充请求后连续三次采样仍充入至少 100 mA 会记录警告。持续掉电说明电池仍在承担负载。

从 70% 降到 60% 时继续停充，从 55% 回充到 60% 时继续充电。低电量和过热同时出现时，日志会记录等待降温的原因。深度休眠可能延迟采样。

热点停充期间首次读取异常会在 2 秒后重试，连续异常时尝试释放控制。服务脚本在子进程异常退出 5 秒后尝试重启。模块目录的 `.pause` 保存当前开机期间的触发条件和开关归属，重启服务后核对节点再恢复控制。整机重启后按新读数判断。

v7.3.1 会在停充后持续误报 Charging 时尝试重发停充通知。开启热点电量控制时，如果系统电量连续三次比通过校验的 BQ27Z561 换算电量高至少 2 个百分点，模块会按换算值判断停充和回充。日志中的原始电量以 0.01% 为单位，控制电量是本次判断采用的百分比。

## 安装与升级

可以直接从 [GitHub Releases](https://github.com/pu-007/new_charger_fix/releases/latest) 下载 `module.zip`，在 BakaSU 等模块管理器里安装并重启。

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
| 2 固定热点 | /sys/class/power_supply/main/cool_mode、/proc/mtk_battery_cmd/current_cmd | 按电量和温度暂停快充和主充 |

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
