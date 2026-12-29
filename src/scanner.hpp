#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace disk {
namespace fs = std::filesystem;
using Size = std::uintmax_t;

struct File {
    fs::path path;
    Size bytes;
    fs::file_time_type modified;
};
struct Group {
    Size bytes;                         // 每份文件的逻辑字节数
    std::vector<fs::path> paths;
    Size extra() const { return paths.empty() ? 0 : (paths.size()-1)*bytes; }
};
struct TypeStat {
    std::string suffix;
    Size count = 0, bytes = 0;
};
struct Issue { fs::path path; std::string reason; };
struct Result {
    fs::path root;
    Size count = 0, bytes = 0, extra = 0, sampled = 0, compared = 0;
    bool cancelled = false;
    std::vector<File> largest;
    std::vector<Group> groups;
    std::vector<TypeStat> types;
    std::vector<Issue> skipped;
};
// 第一个参数表示是否处于查重阶段。回调返回 false 时停止本次扫描。
using Continue = std::function<bool(bool, Size)>;
Result scan(const fs::path& root, const Continue& keepGoing = {}, std::size_t limit = 100);
std::string volume(Size bytes);
std::string csv(const Result& r);
}
