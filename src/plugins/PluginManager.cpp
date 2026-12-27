// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PluginManager.h"
#include "core/Logger.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <mutex>
#include <system_error>
#include <thread>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
namespace RAMFlux::Plugins {
using Core::Logger;
class PluginContextImpl : public IPluginContext {
public:
    void log(const char* message) override {
        Logger::instance().info(std::string("[Plugin] ") + message);
    }
    uint64_t getFreeMemoryBytes() override {
        MEMORYSTATUSEX ms;
        ms.dwLength = sizeof(ms);
        return GlobalMemoryStatusEx(&ms) ? ms.ullAvailPhys : 0;
    }
    uint64_t getStandbyMemoryBytes() override {
        return NtApi::getStandbyMemorySize();
    }
    double getDiskQueueLength() override {
        return NtApi::getDiskQueueLength();
    }
    uint64_t getTotalPhysicalMemory() override {
        MEMORYSTATUSEX ms;
        ms.dwLength = sizeof(ms);
        return GlobalMemoryStatusEx(&ms) ? ms.ullTotalPhys : 0;
    }
    bool setProcessPriority(uint32_t pid, uint32_t priorityClass) override {
        if (pid <= 4 || pid == GetCurrentProcessId()) return false;
        return NtApi::setProcessPriority(pid, priorityClass);
    }
    bool setProcessIoPriority(uint32_t pid, uint32_t priority) override {
        if (pid <= 4 || pid == GetCurrentProcessId()) return false;
        return NtApi::setProcessIoPriority(pid, priority);
    }
    uint32_t getProcessCount() override {
        auto entries = Process::ProcessCache::instance().processes();
        return static_cast<uint32_t>(entries.size());
    }
    bool getProcessInfo(uint32_t index, uint32_t& pid,
        char* name, size_t nameSize, uint64_t& workingSet) override
    {
        auto entries = Process::ProcessCache::instance().processes();
        if(index >= entries.size()) return false;
        const auto& e = entries[index];
        pid = e.pid;
        workingSet = e.workingSet;
        if(name && nameSize > 0) name[0] = '\0';
        if(e.name.empty()) return true;
        if(!name || nameSize == 0) return false;
        int len = WideCharToMultiByte(CP_UTF8, 0, e.name.c_str(),
            -1, name, static_cast<int>(nameSize), nullptr, nullptr);
        if(len <= 0) return false;
        return true;
    }
};
namespace {
constexpr size_t kThumbSize = 32;
// SHA-256 of the signer's leaf certificate if 'path' has a valid Authenticode
// signature; false otherwise.
bool getSignerThumbprint(const std::wstring& path, uint8_t thumbOut[kThumbSize]) {
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = path.c_str();
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA wd{};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fileInfo;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    bool ok = false;
    PCCERT_CONTEXT signer = nullptr;
    if(WinVerifyTrust(nullptr, &policy, &wd) == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA const* prov = WTHelperProvDataFromStateData(wd.hWVTStateData);
        if(prov && prov->csSigners > 0 && prov->pasSigners
            && prov->pasSigners[0].csCertChain > 0 && prov->pasSigners[0].pasCertChain) {
            signer = CertDuplicateCertificateContext(
                prov->pasSigners[0].pasCertChain[0].pCert);
        }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &wd);
    if(signer) {
        DWORD tlen = static_cast<DWORD>(kThumbSize);
        if(CertGetCertificateContextProperty(signer, CERT_HASH_PROP_ID, thumbOut, &tlen)
            && tlen == kThumbSize) {
            ok = true;
        }
        CertFreeCertificateContext(signer);
    }
    return ok;
}
struct SignerPin { bool valid{false}; uint8_t thumb[kThumbSize]{}; };
// Publisher pinning: plugins must be signed by the SAME certificate as
// RAMFlux.exe. A valid-but-foreign signature (any third-party or Microsoft
// signed DLL) is therefore no longer enough to gain in-process execution.
SignerPin appSignerPin() {
    static std::once_flag once;
    static SignerPin pin;
    std::call_once(once, []() {
        wchar_t self[MAX_PATH]{};
        DWORD len = GetModuleFileNameW(nullptr, self, MAX_PATH);
        if(len > 0 && len < MAX_PATH) pin.valid = getSignerThumbprint(self, pin.thumb);
    });
    return pin;
}
} // namespace

static std::string exeDir() {
    wchar_t path[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    // Fail-closed: never fall back to a CWD-relative "plugins" dir (DLL planting).
    if(len==0 || len>=MAX_PATH) return "";
    std::filesystem::path p(path);
    return p.parent_path().string() + "\\plugins";
}
PluginManager::PluginManager() : m_pluginDir(exeDir()) {}
PluginManager::~PluginManager() { unloadAll(); }
std::string PluginManager::name() const { return "PluginManager"; }
bool PluginManager::initialize() {
    Logger::instance().info("[PluginManager] Initializing...");
    if(!m_enabled.load()) return true;
    if(m_pluginDir.empty()) {
        Logger::instance().warn("[PluginManager] Disabled: could not resolve exe directory (fail-closed).");
        return true;
    }
    m_ctx = std::make_unique<PluginContextImpl>();
    std::error_code ec;
    // Ensure absolute plugin dir
    auto absDir = std::filesystem::absolute(m_pluginDir, ec);
    if(ec) absDir = m_pluginDir;
    m_pluginDir = absDir.string();
    if(!std::filesystem::exists(m_pluginDir) &&
        !std::filesystem::create_directory(m_pluginDir, ec)) {
        Logger::instance().warn(std::string("[PluginManager] Cannot create dir: ")
            + m_pluginDir);
        return true;
    }
    for(const auto& entry : std::filesystem::directory_iterator(m_pluginDir, ec)) {
        if(entry.path().extension() != ".dll") continue;
        loadPlugin(entry.path().string());
    }
    Logger::instance().info(std::string("[PluginManager] Loaded ")
        + std::to_string(m_plugins.size()) + " plugins");
    return true;
}
void PluginManager::shutdown() { unloadAll(); }
void PluginManager::loadPlugin(const std::string& path) {
    std::filesystem::path fpath(path);
    std::error_code ec;
    auto canonical = std::filesystem::canonical(fpath, ec);
    if(ec || !std::filesystem::exists(canonical) || canonical.extension() != ".dll") {
        Logger::instance().warn(std::string("[PluginManager] Rejected invalid path: ") + path);
        return;
    }
    // Containment: canonical must be inside plugin dir (symlink/junction escape protection).
    // Require the path to be exactly dirStr followed by a path separator to avoid the
    // "C:\app\plugins2\evil.dll" prefix-match bypass.
    auto pluginDirCanon = std::filesystem::canonical(m_pluginDir, ec);
    if(ec) {
        Logger::instance().warn(std::string("[PluginManager] Rejected: cannot canonicalize plugin dir"));
        return;
    }
    {
        auto canStr = canonical.string();
        auto dirStr = pluginDirCanon.string();
        if(canStr.size() < dirStr.size() + 1 ||
           canStr.compare(0, dirStr.size(), dirStr) != 0 ||
           canStr[dirStr.size()] != '\\') {
            Logger::instance().warn(std::string("[PluginManager] Rejected outside plugin dir: ") + path);
            return;
        }
    }
    // Reject if file size suspicious (>50MB) or too small
    auto fsize = std::filesystem::file_size(canonical, ec);
    if(!ec && (fsize > 50ULL*1024*1024 || fsize < 1024)) {
        Logger::instance().warn(std::string("[PluginManager] Rejected suspicious size: ") + path);
        return;
    }
    // Authenticode gate: unsigned plugin DLLs are refused. A planted DLL
    // without a valid signature can no longer become in-process RCE.
    {
        WINTRUST_FILE_INFO fileInfo{};
        fileInfo.cbStruct = sizeof(fileInfo);
        std::wstring wpath = canonical.wstring();
        fileInfo.pcwszFilePath = wpath.c_str();
        GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        WINTRUST_DATA wd{};
        wd.cbStruct = sizeof(wd);
        wd.dwUIChoice = WTD_UI_NONE;
        wd.fdwRevocationChecks = WTD_REVOKE_NONE;
        wd.dwUnionChoice = WTD_CHOICE_FILE;
        wd.pFile = &fileInfo;
        LONG status = WinVerifyTrust(nullptr, &policy, &wd);
        if(status != ERROR_SUCCESS) {
            Logger::instance().warn(std::string("[PluginManager] Rejected unsigned/untrusted plugin (WinVerifyTrust=0x")
                + std::to_string(static_cast<unsigned long>(status)) + "): " + path);
            return;
        }
        // Publisher pinning (mirrors the Helper's rule for RAMFlux.exe).
        SignerPin app = appSignerPin();
        if(app.valid) {
            uint8_t pluginThumb[kThumbSize]{};
            if(!getSignerThumbprint(wpath, pluginThumb)
                || memcmp(pluginThumb, app.thumb, kThumbSize) != 0) {
                Logger::instance().warn(std::string("[PluginManager] Rejected plugin signed by a different publisher: ") + path);
                return;
            }
        } else {
            Logger::instance().warn(std::string("[PluginManager] App binary unsigned (dev build): publisher pinning disabled for ") + path);
        }
    }
    // Resolve the plugin's own co-located dependencies and system DLLs only.
    // APPLICATION_DIR is deliberately excluded to avoid dependency planting
    // next to a user-writable exe dir.
    HMODULE hDll = LoadLibraryExW(canonical.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    if(!hDll) {
        Logger::instance().warn(std::string("[PluginManager] LoadLibrary failed: ")
            + path);
        return;
    }
    auto createFn = reinterpret_cast<CreatePluginFn>(
        GetProcAddress(hDll, CREATE_PLUGIN_SYM));
    auto destroyFn = reinterpret_cast<DestroyPluginFn>(
        GetProcAddress(hDll, DESTROY_PLUGIN_SYM));
    if(!createFn || !destroyFn) {
        Logger::instance().warn(std::string("[PluginManager] No symbols in: ")
            + path);
        FreeLibrary(hDll);
        return;
    }
    IPlugin* instance = nullptr;
    try {
        instance = createFn();
    } catch(const std::exception& e) {
        Logger::instance().error(std::string("[PluginManager] createPlugin exception in ")
            + path + ": " + e.what());
        FreeLibrary(hDll);
        return;
    } catch(...) {
        Logger::instance().error(std::string("[PluginManager] createPlugin unknown exception in ")
            + path);
        FreeLibrary(hDll);
        return;
    }
    if(!instance) {
        FreeLibrary(hDll);
        Logger::instance().warn(std::string("[PluginManager] createPlugin failed: ")
            + path);
        return;
    }
    bool initOk = false;
    try {
        initOk = instance->initialize(m_ctx.get());
    } catch(const std::exception& e) {
        Logger::instance().error(std::string("[PluginManager] Init exception in ")
            + path + ": " + e.what());
    } catch(...) {
        Logger::instance().error(std::string("[PluginManager] Init unknown exception in ")
            + path);
    }
    if(!initOk) {
        try { instance->shutdown(); } catch(...) {}
        try { destroyFn(instance); } catch(...) {}
        FreeLibrary(hDll);
        Logger::instance().warn(std::string("[PluginManager] Init failed: ")
            + path);
        return;
    }
    LoadedPlugin lp;
    lp.dll = hDll;
    lp.instance = instance;
    lp.destroyFn = destroyFn;
    lp.filePath = path;
    lp.info = instance->info();
    std::string pluginName = lp.info.name;
    std::string pluginVersion = lp.info.version;
    {
        std::lock_guard<std::mutex> lk(m_pluginsMutex);
        m_plugins.push_back(std::move(lp));
    }
    Logger::instance().info(std::string("[PluginManager] Loaded: ")
        + pluginName + " v" + pluginVersion);
}
void PluginManager::unloadAll() {
    m_unloading.store(true);
    auto drainPending = [this]() {
        std::lock_guard<std::mutex> lk(m_pendingMtx);
        for(auto& f : m_pending) { if(f.valid()) f.get(); }
        m_pending.clear();
    };
    drainPending();
    {
        std::lock_guard<std::mutex> lk(m_pluginsMutex);
        for(auto& p : m_plugins) {
            try {
                if(p.instance) {
                    p.instance->shutdown();
                    p.destroyFn(p.instance);
                }
            } catch(...) {
                Logger::instance().error("[PluginManager] Exception during plugin shutdown");
            }
            if(p.dll) FreeLibrary(p.dll);
        }
        m_plugins.clear();
    }
    // Second drain: join executions that were launched concurrently with unload
    // before their modules were freed.
    drainPending();
    m_unloading.store(false);
    Logger::instance().info("[PluginManager] All plugins unloaded");
}
void PluginManager::executeAll() {
    if(!m_enabled.load() || m_unloading.load()) return;
    // Reap completed pending plugin executions to bound memory growth.
    {
        std::lock_guard<std::mutex> lk(m_pendingMtx);
        m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(),
            [](std::shared_future<void>& f) {
                return !f.valid() || f.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready;
            }), m_pending.end());
    }
    std::vector<LoadedPlugin> snapshot;
    {
        std::lock_guard<std::mutex> lk(m_pluginsMutex);
        snapshot = m_plugins;
    }
    for(auto& p : snapshot) {
        try {
            std::shared_future<void> waitFut;
            {
                // Verify membership, launch and register the pending task atomically
                // with respect to unloadAll's module destruction/FreeLibrary.
                std::lock_guard<std::mutex> lk(m_pluginsMutex);
                if(m_unloading.load()) continue;
                bool stillLoaded = false;
                for(auto& q : m_plugins) {
                    if(q.instance == p.instance && q.dll == p.dll) { stillLoaded = true; break; }
                }
                if(!stillLoaded) continue;
                waitFut = std::async(std::launch::async, [inst = p.instance]() {
                    try { inst->execute(); } catch(...) {}
                }).share();
                std::lock_guard<std::mutex> plk(m_pendingMtx);
                m_pending.push_back(waitFut);
            }
            auto start = std::chrono::steady_clock::now();
            auto st = waitFut.wait_for(std::chrono::milliseconds(PLUGIN_TIMEOUT_MS));
            if(st == std::future_status::timeout) {
                Logger::instance().warn(std::string("[PluginManager] Plugin '")
                    + p.info.name + "' exceeded " + std::to_string(PLUGIN_TIMEOUT_MS) + "ms timeout");
            }
            // Handed off: the shared future stays in m_pending until reaped or unloadAll.
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if(elapsed > PLUGIN_WARN_MS) {
                Logger::instance().warn(std::string("[PluginManager] Plugin '")
                    + p.info.name + "' took " + std::to_string(elapsed) + "ms");
            }
        } catch(const std::exception& e) {
            Logger::instance().error(std::string("[PluginManager] Plugin '")
                + p.info.name + "' threw: " + e.what());
        } catch(...) {
            Logger::instance().error(std::string("[PluginManager] Plugin '")
                + p.info.name + "' threw unknown exception");
        }
    }
}

int PluginManager::pluginCount() const {
    std::lock_guard<std::mutex> lk(m_pluginsMutex);
    return static_cast<int>(m_plugins.size());
}
std::vector<LoadedPlugin> PluginManager::plugins() const {
    std::lock_guard<std::mutex> lk(m_pluginsMutex);
    return m_plugins;
}
void PluginManager::setEnabled(bool enabled) { m_enabled = enabled; }
bool PluginManager::isEnabled() const { return m_enabled.load(); }
} // namespace RAMFlux::Plugins
