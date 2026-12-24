#!/system/bin/sh
config=/data/adb/bypass_charge.ini
ui_print "- 旁路供电模块 v7.1 · Redmi Note 10 Pro (chopin)"
[ -s "$MODPATH/module" ] || abort "缺少 arm64 程序，请安装编译后的 module.zip"
set_perm "$MODPATH/module" 0 0 0755
if [ -f "$config" ]; then
    ui_print "- 保留现有配置。使用固定热点模式请参照模块内的默认配置"
else
    cp "$MODPATH/bypass_charge.ini" "$config.tmp" && mv "$config.tmp" "$config" || abort "无法创建配置"
    ui_print "- 固定热点模式，70% 停充，55% 恢复，电池过热时继续停充"
fi
set_perm "$config" 0 0 0600
ui_print "- 配置 $config"
ui_print "- 日志 /data/adb/bypass_charge.log"
ui_print "- 请在热点负载下检查停充后的电量变化和电池电流"
