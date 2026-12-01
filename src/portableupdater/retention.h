#pragma once
#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace zzlogg::maintenance {
namespace fs = std::filesystem;
// Only callers with proof of completion may nominate a directory. The key
// separates installations so each keeps its own most recent recovery backup.
using Completed = std::function<std::optional<std::string>(const fs::path&)>;
inline bool plainTree(const fs::path& path) {
    const auto status = fs::symlink_status(path);
    if (!fs::is_regular_file(status) && !fs::is_directory(status)) return false;
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    if (fs::is_directory(status))
        for (const auto& child : fs::directory_iterator(path))
            if (!plainTree(child.path())) return false;
    return true;
}
// Best-effort maintenance must never turn a completed update into a failure.
// Unknown, failed, incomplete, linked, or unreadable trees are left untouched.
inline void pruneCompleted(const fs::path& root, const Completed& completed,
                           const std::function<fs::file_time_type(const fs::path&)>& timestamp = {}) noexcept {
    try {
        for (auto parent = root; !parent.empty();) {
            const auto status = fs::symlink_status(parent);
            if (!fs::is_directory(status) || fs::is_symlink(status)) return;
#ifdef _WIN32
            if (GetFileAttributesW(parent.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return;
#endif
            auto next = parent.parent_path(); if (next == parent) break; parent = next;
        }
        struct Entry { fs::path path; fs::file_time_type time; };
        std::map<std::string, std::vector<Entry>> groups;
        for (const auto& item : fs::directory_iterator(root)) {
            try {
                if (!fs::is_directory(item.symlink_status()) || !plainTree(item.path())) continue;
                if (const auto key = completed(item.path()))
                    groups[*key].push_back({item.path(), timestamp ? timestamp(item.path()) : fs::last_write_time(item.path())});
            } catch (...) {}
        }
        for (auto& group : groups) {
            auto& entries = group.second;
            std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
                return a.time != b.time ? a.time > b.time : a.path > b.path;
            });
            for (std::size_t index = 1; index < entries.size(); ++index) {
                try {
                    // Revalidate immediately before removal; production elevated
                    // callers additionally hold a protected parent directory lease.
                    if (completed(entries[index].path) == std::optional<std::string>(group.first)
                        && plainTree(entries[index].path)) fs::remove_all(entries[index].path);
                } catch (...) {}
            }
        }
    } catch (...) {}
}
}
