#!/system/bin/sh
config=/data/adb/bypass_charge.ini
ui_print "- 旁路供电模块 v7 · Redmi Note 10 Pro (chopin)"
[ -s "$MODPATH/module" ] || abort "缺少 arm64 程序，请安装编译后的 module.zip"
set_perm "$MODPATH/module" 0 0 0755
if [ -f "$config" ]; then
    ui_print "- 保留现有配置。模式 0 为夜间，1 为电流"
else
    cp "$MODPATH/bypass_charge.ini" "$config.tmp" && mv "$config.tmp" "$config" || abort "无法创建配置"
fi
set_perm "$config" 0 0 0600
ui_print "- 配置 $config"
ui_print "- 日志 /data/adb/bypass_charge.log"
ui_print "- 节点支持取决于内核，暂停输入可能导致电池放电"
