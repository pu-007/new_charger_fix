#pragma once
#include <cstdio>
#include <memory>
#include <set>
#include <string>

inline std::string foregroundPackage(const std::string &line) {
    // Android 版本和 ROM 使用不同的 ActivityRecord / Window 标记。
    for (const char *marker : {"topResumedActivity", "mTopResumedActivity", "mResumedActivity",
                               "ResumedActivity:", "mCurrentFocus=", "mFocusedApp="}) {
        auto start = line.find(marker);
        if (start == std::string::npos) continue;
        const auto slash = line.find('/', start);
        if (slash == std::string::npos) continue;
        const auto before = line.find_last_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._", slash - 1);
        return line.substr(before + 1, slash - before - 1);
    }
    return {};
}

inline bool gameInForeground(const std::set<std::string> &games) {
    if (games.empty()) return false;
    for (const auto *command : {"/system/bin/dumpsys -t 3 activity activities",
                                "/system/bin/dumpsys -t 3 window windows"}) {
        const auto closePipe = [](FILE *file) { pclose(file); };
        std::unique_ptr<FILE, decltype(closePipe)> pipe(popen(command, "r"), closePipe);
        if (!pipe) continue;
        char line[2048];
        bool found = false, match = false;
        while (fgets(line, sizeof(line), pipe.get())) {
            const auto package = foregroundPackage(line);
            if (package.empty()) continue;
            found = true;
            if (games.count(package)) match = true;
        }
        if (found) return match;
    }
    return false;
}
