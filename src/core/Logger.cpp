// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "Logger.h"
#include <algorithm>
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <filesystem>
#include <windows.h>
namespace fs = std::filesystem;
namespace RAMFlux::Core {
Logger& Logger::instance() {
    static Logger inst;
    return inst;
}
void Logger::setMaxLogSize(size_t bytes) { m_maxLogSize = bytes; }
void Logger::setMaxBackupFiles(int count) { m_maxBackupFiles = std::max(0, count); }
void Logger::setCompressBackups(bool compress) { m_compressBackups = compress; }
void Logger::setLogFile(const std::string& path) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if(m_file.is_open()) m_file.close();
    m_logPath = path;
    m_currentSize = 0;
    try {
        if(fs::exists(path)) m_currentSize = static_cast<size_t>(fs::file_size(path));
    } catch(...) { /* ignore */ }
    m_file.open(path, std::ios::app);
}
void Logger::setMinLevel(LogLevel level) { m_minLevel = level; }
void Logger::setCallback(LogCallback cb) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_callback = std::move(cb);
}
void Logger::log(LogLevel level, const std::string& message) {
    if(level < m_minLevel) return;
    std::string line = "[" + currentTimestamp() + "] [" + levelToString(level) + "] " + message;
    LogCallback cb;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        cb = m_callback;
        if(m_consoleOutput) {
            if(level == LogLevel::Error) std::cerr << line << std::endl;
            else std::cout << line << std::endl;
        }
        if(m_file.is_open()) {
            m_file << line << std::endl;
            m_file.flush();
            m_currentSize += line.size() + 1;
            if(m_currentSize >= m_maxLogSize && m_maxLogSize > 0) {
                m_file.close();
                rotateLog();
                m_currentSize = 0;
                m_file.open(m_logPath, std::ios::app);
            }
        }
    }
    if(cb) {
        cb(level, line);
    }
}
void Logger::rotateLog() {
    try {
        std::error_code ec;
        if(m_maxBackupFiles == 0) {
            fs::remove(m_logPath, ec);
            return;
        }
        std::string oldest = m_logPath + "." + std::to_string(m_maxBackupFiles);
        fs::remove(oldest, ec);
        for(int i = m_maxBackupFiles - 1; i >= 1; --i) {
            std::string src = m_logPath + "." + std::to_string(i);
            std::string dst = m_logPath + "." + std::to_string(i + 1);
            if(fs::exists(src))
                fs::rename(src, dst, ec);
        }
        if(fs::exists(m_logPath))
            fs::rename(m_logPath, m_logPath + ".1", ec);
    } catch(...) { /* rotation best-effort */ }
}
void Logger::debug(const std::string& message) { log(LogLevel::Debug, message); }
void Logger::info(const std::string& message) { log(LogLevel::Info, message); }
void Logger::warn(const std::string& message) { log(LogLevel::Warning, message); }
void Logger::error(const std::string& message) { log(LogLevel::Error, message); }
Logger::Logger() = default;
Logger::~Logger() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if(m_file.is_open()) m_file.close();
}
std::string Logger::levelToString(LogLevel level) const {
    switch(level) {
    case LogLevel::Debug:   return "DEBUG";
    case LogLevel::Info:    return "INFO";
    case LogLevel::Warning: return "WARN";
    case LogLevel::Error:   return "ERROR";
    }
    return "UNKNOWN";
}
std::string Logger::currentTimestamp() const {
    auto now = std::chrono::system_clock::now();
    auto t = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()) % 1000;
    std::tm tm;
    localtime_s(&tm, &t);
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << '.'
        << std::setfill('0') << std::setw(3) << ms.count();
    return oss.str();
}
} // namespace RAMFlux::Core
