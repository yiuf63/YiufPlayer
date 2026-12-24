#include "utils/atomic_file.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace muvik {

namespace {

std::atomic<unsigned long> g_tmp_counter{0};

} // namespace

bool atomicWriteFile(const std::string& path, const std::string& content,
                     bool owner_only) {
    if (path.empty()) return false;

    std::error_code ec;
    const fs::path target(path);
    const fs::path dir = target.parent_path().empty() ? fs::path(".") : target.parent_path();
    fs::create_directories(dir, ec);

    // 临时文件名带 pid + 计数器，避免同进程多线程 / 多进程撞名
    const unsigned long seq = g_tmp_counter.fetch_add(1, std::memory_order_relaxed);
#if defined(_WIN32)
    (void)owner_only;
    const std::string tmp = (dir / (target.filename().string() + ".tmp." +
                                    std::to_string(static_cast<long>(_getpid())) + "." +
                                    std::to_string(seq))).string();
    int fd = ::_open(tmp.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                     _S_IREAD | _S_IWRITE);
    if (fd < 0) return false;
    size_t written = 0;
    while (written < content.size()) {
        const unsigned chunk = static_cast<unsigned>(
            std::min<size_t>(content.size() - written, 1u << 30));
        int n = ::_write(fd, content.data() + written, chunk);
        if (n > 0) {
            written += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            ::_close(fd);
            ::_unlink(tmp.c_str());
            return false;
        }
    }
    if (::_commit(fd) != 0) {
        ::_close(fd);
        ::_unlink(tmp.c_str());
        return false;
    }
    if (::_close(fd) != 0) {
        ::_unlink(tmp.c_str());
        return false;
    }
    if (!MoveFileExA(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::_unlink(tmp.c_str());
        return false;
    }
    return true;
#else
    const std::string tmp = (dir / (target.filename().string() + ".tmp." +
                                    std::to_string(static_cast<long>(::getpid())) + "." +
                                    std::to_string(seq))).string();

    const mode_t mode = owner_only ? (S_IRUSR | S_IWUSR) : (S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    if (fd < 0) return false;

    size_t written = 0;
    while (written < content.size()) {
        ssize_t n = ::write(fd, content.data() + written, content.size() - written);
        if (n > 0) {
            written += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            ::close(fd);
            ::unlink(tmp.c_str());
            return false;
        }
    }
    // 确保数据落盘再替换，否则断电后可能出现「新文件名 + 空内容」
    if (::fsync(fd) != 0) {
        ::close(fd);
        ::unlink(tmp.c_str());
        return false;
    }
    if (owner_only) {
        // 显式 chmod，兼容 umask 与已存在的目标权限
        ::fchmod(fd, S_IRUSR | S_IWUSR);
    }
    if (::close(fd) != 0) {
        ::unlink(tmp.c_str());
        return false;
    }

    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        return false;
    }

    // 目录 fsync：让 rename 本身也持久化（失败不致命，部分文件系统不支持）
    int dir_fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC);
    if (dir_fd >= 0) {
        ::fsync(dir_fd);
        ::close(dir_fd);
    }
    return true;
#endif
}

bool readWholeFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad()) return false;
    out = ss.str();
    return true;
}

} // namespace muvik
