#pragma once
#include <charconv>
#include <fcntl.h>
#include <fstream>
#include <optional>
#include <string>
#include <unistd.h>

inline std::string readNode(const std::string &path) {
    std::ifstream file(path);
    std::string value;
    std::getline(file, value);
    return value;
}

inline std::optional<int> readNumber(const std::string &path) {
    const auto value = readNode(path);
    int number;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, number);
    if (result.ec != std::errc{} || result.ptr != end) return std::nullopt;
    return number;
}

inline bool writeNumber(const std::string &path, int value) {
    const auto data = std::to_string(value) + "\n";
    const int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const auto count = write(fd, data.data(), data.size());
    close(fd);
    return count == static_cast<ssize_t>(data.size());
}
