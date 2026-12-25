#!/system/bin/sh
cd "${0%/*}" || exit 1
umask 077
while [ "$(getprop sys.boot_completed)" != 1 ]; do
    if [ -f disable ] || [ -f remove ] || [ ! -f module.prop ]; then exit 0; fi
    sleep 3
done
while [ -f module.prop ] && [ ! -f disable ] && [ ! -f remove ]; do
    ./module
    case $? in
        0|2) exit 0 ;; # 正常退出或已有实例
    esac
    sleep 5
done
