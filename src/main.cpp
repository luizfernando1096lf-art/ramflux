// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include <QApplication>
#include <QTimer>
#include <QIcon>
#include <QSettings>
#include <QLocalServer>
#include <QLocalSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <algorithm>
#include <cstdio>
#include <vector>
#include "shared/Constants.h"
#include "shared/CliSettings.h"
#include "shared/StartupMarker.h"
#include <atomic>
#include <csignal>
#include <chrono>
#include <thread>
#include <windows.h>
#include <psapi.h>
#include <dbghelp.h>
#ifdef _MSC_VER
#pragma comment(lib, "psapi.lib")
#endif
#include "core/Logger.h"
#include "core/TransactionJournal.h"
#include "ntapi/FluxNTAPI.h"
#include "core/FluxCore.h"
#include "telemetry/FluxTelemetry.h"
#include "cleaner/FluxCleaner.h"
#include "optimizer/FluxOptimizer.h"
#include "scheduler/FluxScheduler.h"
#include "analyzer/FluxProcessAnalyzer.h"
#include "gamemode/FluxGameMode.h"
#include "mining/FluxMiningMode.h"
#include "profiles/ProfileManager.h"
#include "leakhunter/LeakHunter.h"
#include "ai/HeuristicEngine.h"
#include "plugins/PluginManager.h"
#include "rules/ProcessRulesEngine.h"
#include "classifier/FluxClassifier.h"
#include "profiles/AutoProfileLearner.h"
#include "i18n/TranslationManager.h"
#include "ui/MainWindow.h"
#include "benchmark/BenchmarkRunner.h"
#include "io/ConfigIO.h"
using RAMFlux::Core::Logger;
using RAMFlux::markStartup;
using namespace RAMFlux::Cli;
static std::atomic<bool> g_running{
true};
extern "C" void signalHandler(int) {    g_running = false; }
LONG WINAPI crashHandler(EXCEPTION_POINTERS* ex) {
    char tempDir[MAX_PATH] = {0};
    if(!GetTempPathA(MAX_PATH, tempDir)) tempDir[0] = '\0';
    std::string logPath = std::string(tempDir) + "RAMFlux_crash.log";
    std::string dmpPath = std::string(tempDir) + "RAMFlux_crash.dmp";
    FILE* crashLog = nullptr;
    fopen_s(&crashLog, logPath.c_str(), "w");
    if(crashLog) {
        fprintf(crashLog, "RAMFlux CRASH\nException code: 0x%08lX\nException address: %p\n",
            (unsigned long)ex->ExceptionRecord->ExceptionCode, ex->ExceptionRecord->ExceptionAddress);
            void* stack[64];
            WORD frames = CaptureStackBackTrace(0, 64, stack, nullptr);
            fprintf(crashLog, "Stack trace (%d frames):\n", frames);
            for(WORD i = 0; i < frames; ++i)
                fprintf(crashLog, "  [%02d] %p\n", i, stack[i]);
            fprintf(crashLog, "\nLoaded modules:\n");
            HMODULE mods[1024];
            DWORD needed;
            if(EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) {
                DWORD numMods = needed / sizeof(HMODULE);
                if(numMods > 1024) numMods = 1024;
                for(DWORD i = 0; i < numMods; i++) {
                    MODULEINFO mi;
                    if(!GetModuleInformation(GetCurrentProcess(), mods[i], &mi, sizeof(mi))) continue;
                    DWORD_PTR base = (DWORD_PTR)mi.lpBaseOfDll;
                    char name[MAX_PATH];
                    GetModuleBaseNameA(GetCurrentProcess(), mods[i], name, sizeof(name));
                    fprintf(crashLog, "  0x%llX  %s\n", (unsigned long long)base, name);
                }
            }
            fclose(crashLog);
    }
    HANDLE hFile = CreateFileA(dmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(hFile != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{};
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = ex;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
            hFile, MiniDumpWithIndirectlyReferencedMemory, &mei, nullptr, nullptr);
        CloseHandle(hFile);
    }
    char msg[4096];
    char stackBuf[2048] = "";
    void* stack[64];
    WORD frames = CaptureStackBackTrace(0, 64, stack, nullptr);
    for(WORD i = 0; i < frames && i < 12; ++i) {
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%p\n", stack[i]);
        strncat_s(stackBuf, sizeof(stackBuf), tmp, _TRUNCATE);
    }
    snprintf(msg, sizeof(msg),
        "RAMFlux encountered a fatal error.\n\n"
        "Exception code: 0x%08lX\n"
        "Address: %p\n\n"
        "Call stack:\n%s\n"
        "Crash dump: RAMFlux_crash.dmp\n\n"
        "Please report this issue with the dump file.",
        (unsigned long)ex->ExceptionRecord->ExceptionCode, ex->ExceptionRecord->ExceptionAddress, stackBuf);
    MessageBoxA(nullptr, msg, "RAMFlux Error", MB_ICONERROR | MB_OK);
    TerminateProcess(GetCurrentProcess(), 1);
    return EXCEPTION_EXECUTE_HANDLER;
}
namespace {

struct CliOptions {
    bool headless{false};
    bool cleanOnce{false};
    bool reportOnce{false};
    bool jsonReport{false};
    bool optimizeOnce{false};
    bool onceFlag{false};
    bool showHelp{false};
    bool benchmarkMode{false};
    int benchBaseline{60};
    int benchPostOpt{120};
    int benchPressure{30};
    bool benchSkipPressure{false};
    std::string benchOutput{".\\benchmark_results"};
    bool statusOnce{false};
    bool profileSet{false};
    std::string profileArg;
    int configOp{0}; // 1 = show, 2 = set
    std::string configKey;
    std::string configValue;
    std::string exportPath;
    std::string language;
};

void printJson(const QJsonObject& obj) {
    const QByteArray out = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    fprintf(stdout, "%s\n", out.constData());
    fflush(stdout);
}

} // namespace

int main(int argc, char* argv[]) {
    CliOptions opt;
    for(int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if(arg == "--headless" || arg == "--silent" || arg == "-h" || arg == "--daemon") {
            opt.headless = true;
        } else if(arg == "--clean" || arg == "-c") {
            opt.cleanOnce = true;
        } else if(arg == "--report" || arg == "-r") {
            opt.reportOnce = true;
        } else if(arg == "--json" || arg == "-j") {
            opt.jsonReport = true;
        } else if(arg == "--optimize") {
            opt.optimizeOnce = true;
            opt.headless = true;
        } else if(arg == "--once") {
            opt.onceFlag = true;
            opt.headless = true;
        } else if(arg == "--status") {
            opt.statusOnce = true;
            opt.headless = true;
        } else if(arg == "--help" || arg == "--usage") {
            opt.showHelp = true;
        } else if(arg == "--profile") {
            if(i + 1 < argc) {
                opt.profileSet = true;
                opt.profileArg = argv[++i];
                opt.headless = true;
            } else {
                fprintf(stderr, "Missing value for --profile\n");
                return 2;
            }
        } else if(arg == "--config") {
            if(i + 1 < argc && std::string(argv[i + 1]) == "set") {
                if(i + 3 < argc) {
                    opt.configOp = 2;
                    opt.configKey = argv[i + 2];
                    opt.configValue = argv[i + 3];
                    i += 3;
                    opt.headless = true;
                } else {
                    fprintf(stderr, "Usage: --config set <key> <value>\n");
                    return 2;
                }
            } else {
                if(i + 1 < argc && std::string(argv[i + 1]) == "show") ++i;
                opt.configOp = 1;
                opt.headless = true;
            }
        } else if(arg == "--lang") {
            if(i + 1 < argc) {
                opt.language = argv[++i];
            } else {
                fprintf(stderr, "Missing value for --lang\n");
                return 2;
            }
        } else if(arg == "--export") {
            if(i + 1 < argc) {
                opt.exportPath = argv[++i];
                opt.headless = true;
            } else {
                fprintf(stderr, "Missing path for --export\n");
                return 2;
            }
        } else if(arg == "--benchmark" || arg == "-b") {
            opt.benchmarkMode = true;
            auto readIntArg = [&](int& dst, int lo, int hi) {
                if(i + 1 < argc && argv[i + 1][0] != '-') {
                    try { dst = std::max(lo, std::min(hi, std::stoi(argv[++i]))); }
                    catch(...) { /* keep default on malformed argument */ }
                }
            };
            readIntArg(opt.benchBaseline, 5, 600);
            readIntArg(opt.benchPostOpt, 5, 600);
        } else if(arg == "--bench-no-pressure") {
            opt.benchSkipPressure = true;
        } else if(arg == "--bench-output" && i + 1 < argc) {
            opt.benchOutput = argv[++i];
        }
    }
    if(opt.onceFlag && !opt.cleanOnce && !opt.optimizeOnce && !opt.reportOnce && !opt.benchmarkMode
        && !opt.statusOnce && !opt.profileSet && opt.configOp == 0 && opt.exportPath.empty()) {
        // A bare --once is treated as a one-shot report so it never hangs in daemon mode.
        opt.reportOnce = true;
    }
    if(opt.showHelp) {
        fprintf(stdout, "RAMFlux %s - Intelligent Memory Orchestrator\n", RAMFlux::Constants::APP_VERSION);
        fprintf(stdout, "Usage: RAMFlux [options]\n");
        fprintf(stdout, "  --headless, -h         Run without GUI\n");
        fprintf(stdout, "  --optimize             One-shot intelligent optimize (headless, uses priority-aware standby)\n");
        fprintf(stdout, "  --clean, -c            One-shot deep clean\n");
        fprintf(stdout, "  --report, -r           Print memory report and exit\n");
        fprintf(stdout, "  --status               Print status summary and exit\n");
        fprintf(stdout, "  --json, -j             JSON output (report/status/optimize/benchmark/config/profile/export)\n");
        fprintf(stdout, "  --once                 Exit after one operation (with --optimize/--clean)\n");
        fprintf(stdout, "  --profile <n|name>     Switch active profile (0-5 or economy/balanced/performance/gaming/mining/custom)\n");
        fprintf(stdout, "  --config [show]        Print persisted settings\n");
        fprintf(stdout, "  --config set <k> <v>   Persist a setting value (restart required to apply)\n");
        fprintf(stdout, "  --export <file>        Export configuration JSON and exit\n");
        fprintf(stdout, "  --lang <code>          UI language: en, pt_BR or auto (default from settings)\n");
        fprintf(stdout, "  --benchmark, -b [baseSec] [postSec]\n");
        fprintf(stdout, "                         Run benchmark (append --json for JSON on stdout)\n");
        fprintf(stdout, "  --bench-no-pressure    Skip the RAM pressure phase during benchmark\n");
        fprintf(stdout, "  --bench-output <dir>   Benchmark output directory (default .\\benchmark_results)\n");
        fprintf(stdout, "  --help                 Show this help\n");
        return 0;
    }

    SetUnhandledExceptionFilter(crashHandler);
    SetErrorMode(SEM_FAILCRITICALERRORS);
    // DLL hijacking hardening: must run before QApplication/Qt plugin loads.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetDllDirectoryW(L"");
    markStartup("Init begin");
    QApplication app(argc, argv);
    app.setApplicationName("RAMFlux");
    app.setApplicationVersion(RAMFlux::Constants::APP_VERSION);
    app.setOrganizationName("RAMFlux");
    app.setWindowIcon(QIcon(":/app.ico"));
    {
        QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
        const QString requested = opt.language.empty()
            ? s.value("language", "auto").toString()
            : QString::fromStdString(opt.language);
        RAMFlux::I18n::TranslationManager::instance().install(requested);
        Logger::instance().info(std::string("[RAMFlux] UI language: ")
            + RAMFlux::I18n::TranslationManager::instance().currentLanguage().toStdString());
    }
    Logger::instance().setLogFile("RAMFlux.log");
    if(!opt.headless) {
        Logger::instance().info("[RAMFlux] Initializing GUI...");
    }

    // Single-instance guard for the GUI: a second launch asks the running window to show
    // itself instead of spawning a duplicate scheduler/cleaner/QoS enforcer. CLI one-shots
    // (--report, --benchmark, etc.) are intentionally not blocked by this lock.
    const bool guiMode = !opt.headless && !opt.cleanOnce && !opt.optimizeOnce && !opt.benchmarkMode
        && !opt.reportOnce && !opt.statusOnce && !opt.profileSet && opt.configOp == 0
        && opt.exportPath.empty();
    QLocalServer* instanceServer = nullptr;
    if(guiMode) {
        const QString instanceName = QStringLiteral("RAMFlux-UI-%1")
            .arg(qEnvironmentVariable("USERNAME", QStringLiteral("default")));
        QLocalSocket probe;
        probe.connectToServer(instanceName);
        if(probe.waitForConnected(300)) {
            probe.write("show\n");
            probe.flush();
            probe.waitForBytesWritten(300);
            return 0;
        }
        QLocalServer::removeServer(instanceName);
        instanceServer = new QLocalServer(&app);
        if(!instanceServer->listen(instanceName)) {
            Logger::instance().warn(std::string("[RAMFlux] Single-instance server failed: ")
                + instanceServer->errorString().toStdString());
            delete instanceServer;
            instanceServer = nullptr;
        }
    }

    markStartup("Register modules");
    auto& core = RAMFlux::Core::FluxCore::instance();
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Telemetry::FluxTelemetry>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Cleaner::FluxCleaner>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Optimizer::FluxOptimizer>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Scheduler::FluxScheduler>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Analyzer::FluxProcessAnalyzer>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::GameMode::FluxGameMode>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Mining::FluxMiningMode>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Profiles::ProfileManager>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::LeakHunter::LeakHunter>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::AI::HeuristicEngine>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Rules::ProcessRulesEngine>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Classifier::FluxClassifier>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Plugins::PluginManager>());
    core.moduleManager().registerModule(std::make_unique<RAMFlux::Power::PowerManager>());
    markStartup("All modules registered");
    if(!core.bootstrap()) {
        return 1;
    }
    // Apply the persisted AI heuristics toggle in every mode (CLI/headless included);
    // the GUI re-applies it in MainWindow::loadSavedSettings once settings are visible.
    {
        QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
        auto* heuristic = dynamic_cast<RAMFlux::AI::HeuristicEngine*>(
            core.moduleManager().getModule("HeuristicEngine"));
        if(heuristic) heuristic->setEnabled(s.value("aiHeuristics", true).toBool());
    }

    if(opt.cleanOnce) {
        Logger::instance().info("[RAMFlux] Running one-shot clean (--clean)");
        auto* cleaner = dynamic_cast<RAMFlux::Cleaner::FluxCleaner*>(
            core.moduleManager().getModule("FluxCleaner"));
        bool ok = false;
        if(cleaner) {
            ok = cleaner->deepClean();
            Logger::instance().info(std::string("[RAMFlux] Clean ") + (ok ? "completed" : "failed (cooldown)"));
        }
        if(opt.jsonReport) {
            QJsonObject out;
            out["cleaned"] = ok;
            printJson(out);
        }
        core.shutdown();
        return 0;
    }

    if(opt.optimizeOnce) {
        Logger::instance().info("[RAMFlux] Running one-shot intelligent optimize (--optimize)");
        // Wait for telemetry to populate (MemoryCollector interval ~1s)
        std::this_thread::sleep_for(std::chrono::seconds(3));
        auto* telemetry = dynamic_cast<RAMFlux::Telemetry::FluxTelemetry*>(
            core.moduleManager().getModule("FluxTelemetry"));
        auto* cleaner = dynamic_cast<RAMFlux::Cleaner::FluxCleaner*>(
            core.moduleManager().getModule("FluxCleaner"));
        bool ok = false;
        uint64_t recovered = 0;
        if(telemetry && cleaner) {
            auto snap = telemetry->lastSnapshot();
            uint64_t before = RAMFlux::NtApi::getStandbyMemorySize();
            ok = cleaner->intelligentStandbyClean(snap);
            if(!ok) ok = cleaner->trimColdPages();
            uint64_t after = RAMFlux::NtApi::getStandbyMemorySize();
            recovered = (before > after) ? (before - after) : 0;
            if(opt.jsonReport) {
                QJsonObject out;
                out["optimized"] = ok;
                out["recoveredMB"] = static_cast<qint64>(recovered / (1024 * 1024));
                out["pressure"] = static_cast<qint64>(snap.pressureScore);
                out["standbyMB"] = static_cast<qint64>(snap.standbyMemory / (1024 * 1024));
                printJson(out);
            } else {
                Logger::instance().info(std::string("[RAMFlux] Optimize ") + (ok ? "completed" : "skipped")
                    + ", recovered " + std::to_string(recovered / (1024 * 1024)) + " MB");
            }
        }
        core.shutdown();
        return 0;
    }

    if(opt.benchmarkMode) {
        Logger::instance().info("[RAMFlux] Running benchmark mode");
        RAMFlux::Benchmark::BenchmarkConfig cfg;
        cfg.baselineDurationSec = opt.benchBaseline;
        cfg.postOptDurationSec = opt.benchPostOpt;
        cfg.pressureDurationSec = opt.benchPressure;
        cfg.skipPressure = opt.benchSkipPressure;
        cfg.outputDir = opt.benchOutput;
        RAMFlux::Benchmark::BenchmarkRunner runner(cfg);
        const bool ok = runner.run();
        if(ok) {
            runner.generateReport();
            auto& r = runner.report();
            Logger::instance().info(std::string("[RAMFlux] Benchmark complete — Efficiency Score: ") + std::to_string(r.efficiencyScore) + "/100");
            if(opt.jsonReport) {
                QJsonObject out;
                out["appVersion"] = QString::fromStdString(r.appVersion);
                out["timestamp"] = QString::fromStdString(r.timestamp);
                out["efficiencyScore"] = r.efficiencyScore;
                out["freeMemImprovementPct"] = r.freeMemImprovementPct;
                out["standbyReductionPct"] = r.standbyReductionPct;
                out["hardFaultChangePct"] = r.hardFaultChangePct;
                out["pressureReductionPct"] = r.pressureReductionPct;
                out["avgMemoryRecoveredGB"] = r.avgMemoryRecoveredGB;
                out["avgStandbyReductionGB"] = r.avgStandbyReductionGB;
                out["hardFaultsDelta"] = r.hardFaultsDelta;
                out["standbyReclaimedBytes"] = static_cast<qint64>(r.standbyReclaimedBytes);
                out["totalBytesRecovered"] = static_cast<qint64>(r.totalBytesRecovered);
                out["outputDir"] = QString::fromStdString(cfg.outputDir);
                printJson(out);
            } else {
                Logger::instance().info("=== RAMFlux Benchmark Summary ===");
                Logger::instance().info(std::string("Efficiency Score:     ") + std::to_string(r.efficiencyScore) + " / 100");
                Logger::instance().info(std::string("Free RAM Improvement: ") + std::to_string(r.freeMemImprovementPct) + "%");
                Logger::instance().info(std::string("Standby Reduction:    ") + std::to_string(r.standbyReductionPct) + "%");
                Logger::instance().info(std::string("Hard Fault Change:    ") + std::to_string(r.hardFaultChangePct) + "%");
                Logger::instance().info(std::string("Hard Fault Delta:     ") + std::to_string(r.hardFaultsDelta) + " /s");
                Logger::instance().info(std::string("Standby Reclaimed:    ") + std::to_string(r.standbyReclaimedBytes / (1024 * 1024)) + " MB");
                Logger::instance().info(std::string("Pressure Reduction:   ") + std::to_string(r.pressureReductionPct) + "%");
                Logger::instance().info(std::string("Total Recovered:      ") + std::to_string(r.totalBytesRecovered / (1024 * 1024)) + " MB");
                Logger::instance().info("===============================");
            }
        } else {
            Logger::instance().error("[RAMFlux] Benchmark failed");
            if(opt.jsonReport) {
                QJsonObject out;
                out["error"] = "benchmark_failed";
                printJson(out);
            }
        }
        core.shutdown();
        return ok ? 0 : 1;
    }

    if(opt.profileSet) {
        const QString requested = QString::fromStdString(opt.profileArg);
        const int idx = findProfileIndex(requested);
        if(idx < 0) {
            fprintf(stderr, "Invalid profile '%s'. Use 0-5 or economy/balanced/performance/gaming/mining/custom.\n",
                opt.profileArg.c_str());
            core.shutdown();
            return 2;
        }
        auto* pm = dynamic_cast<RAMFlux::Profiles::ProfileManager*>(
            core.moduleManager().getModule("ProfileManager"));
        if(pm) pm->setProfile(static_cast<RAMFlux::Constants::ProfileType>(idx));
        QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
        s.setValue("profileIndex", idx);
        s.setValue("profile", idx);
        s.sync();
        const char* name = RAMFlux::Constants::ProfileNames[idx];
        if(opt.jsonReport) {
            QJsonObject out;
            out["profileIndex"] = idx;
            out["profileName"] = QString::fromLatin1(name);
            printJson(out);
        } else {
            fprintf(stdout, "Profile set to %s (%d)\n", name, idx);
            fflush(stdout);
        }
        core.shutdown();
        return 0;
    }

    if(opt.configOp != 0) {
        QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
        if(opt.configOp == 1) {
            const auto keys = s.allKeys();
            if(opt.jsonReport) {
                QJsonObject out;
                for(const auto& k : keys) {
                    if(isInternalConfigKey(k) || k.size() > 128) continue;
                    out.insert(k, QJsonValue::fromVariant(s.value(k)));
                }
                printJson(out);
            } else {
                std::vector<QString> sorted(keys.begin(), keys.end());
                std::sort(sorted.begin(), sorted.end(), [](const QString& a, const QString& b) {
                    return a.compare(b, Qt::CaseInsensitive) < 0;
                });
                for(const auto& k : sorted) {
                    if(isInternalConfigKey(k) || k.size() > 128) continue;
                    fprintf(stdout, "%s=%s\n", k.toUtf8().constData(), s.value(k).toString().toUtf8().constData());
                }
                fflush(stdout);
            }
            core.shutdown();
            return 0;
        }
        const QString key = QString::fromStdString(opt.configKey);
        const QString keyLower = key.toLower();
        const QString value = QString::fromStdString(opt.configValue);
        bool written = false;
        QJsonValue jsonValue;
        if(keyLower == "profileindex" || keyLower == "profile") {
            const int idx = findProfileIndex(value);
            if(idx >= 0) {
                s.setValue("profileIndex", idx);
                s.setValue("profile", idx);
                auto* pm = dynamic_cast<RAMFlux::Profiles::ProfileManager*>(
                    core.moduleManager().getModule("ProfileManager"));
                if(pm) pm->setProfile(static_cast<RAMFlux::Constants::ProfileType>(idx));
                jsonValue = idx;
                written = true;
            }
        } else if(keyLower == "language") {
            const QString raw = value.trimmed().toLower();
            if(raw == "auto") {
                s.setValue("language", QStringLiteral("auto"));
                jsonValue = QStringLiteral("auto");
                written = true;
            } else {
                const QString resolved = RAMFlux::I18n::TranslationManager::resolveLanguage(value);
                const bool known = (raw == "en" || raw == "english" ||
                    raw.startsWith("pt") || raw == "portuguese");
                if(known) {
                    s.setValue("language", resolved);
                    jsonValue = resolved;
                    written = true;
                }
            }
        } else if(isBoolSettingKey(keyLower)) {
            bool b = false;
            if(parseBoolSetting(value, b)) {
                s.setValue(canonicalSettingKey(keyLower), b);
                jsonValue = b;
                written = true;
            }
        } else {
            int n = 0;
            if(parseClampedIntSetting(keyLower, value, n)) {
                s.setValue(canonicalSettingKey(keyLower), n);
                jsonValue = n;
                written = true;
            }
        }
        if(!written) {
            fprintf(stderr, "Unknown setting or invalid value: %s=%s\n", opt.configKey.c_str(), opt.configValue.c_str());
            core.shutdown();
            return 2;
        }
        s.sync();
        if(opt.jsonReport) {
            QJsonObject out;
            out["setting"] = keyLower;
            out["value"] = jsonValue;
            printJson(out);
        } else {
            fprintf(stdout, "%s updated (restart required to apply)\n", keyLower.toUtf8().constData());
            fflush(stdout);
        }
        core.shutdown();
        return 0;
    }

    if(!opt.exportPath.empty()) {
        auto data = RAMFlux::IO::collectExportData();
        const QString path = QString::fromLocal8Bit(opt.exportPath.c_str());
        const bool ok = RAMFlux::IO::exportToFile(data, path);
        if(ok) {
            Logger::instance().info("[RAMFlux] Configuration exported to " + opt.exportPath);
        } else {
            Logger::instance().error("[RAMFlux] Failed to export configuration to " + opt.exportPath);
        }
        if(opt.jsonReport) {
            QJsonObject out;
            out["exported"] = ok;
            out["path"] = path;
            out["rules"] = static_cast<int>(data.rules.size());
            out["qosRules"] = static_cast<int>(data.qosRules.size());
            printJson(out);
        } else if(ok) {
            fprintf(stdout, "Configuration exported to %s\n", opt.exportPath.c_str());
            fflush(stdout);
        } else {
            fprintf(stderr, "Failed to export configuration to %s\n", opt.exportPath.c_str());
        }
        core.shutdown();
        return ok ? 0 : 1;
    }

    if(opt.statusOnce) {
        using namespace RAMFlux::NtApi;
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatusEx(&ms);
        auto* telemetry = dynamic_cast<RAMFlux::Telemetry::FluxTelemetry*>(
            core.moduleManager().getModule("FluxTelemetry"));
        auto snap = telemetry ? telemetry->lastSnapshot() : RAMFlux::Telemetry::MemorySnapshot{};
        auto* profileMgr = dynamic_cast<RAMFlux::Profiles::ProfileManager*>(
            core.moduleManager().getModule("ProfileManager"));
        int profileIdx = profileMgr ? static_cast<int>(profileMgr->activeProfile()) : 1;
        if(profileIdx < 0 || profileIdx > 5) profileIdx = 1;
        auto* heuristic = dynamic_cast<RAMFlux::AI::HeuristicEngine*>(
            core.moduleManager().getModule("HeuristicEngine"));
        const int qosRuleCount = heuristic ? static_cast<int>(heuristic->qos().rules().size()) : 0;
        const bool qosEnabled = heuristic ? heuristic->qos().isEnabled() : false;
        const bool heuristicsEnabled = heuristic ? heuristic->isEnabled() : false;
        auto* rules = dynamic_cast<RAMFlux::Rules::ProcessRulesEngine*>(
            core.moduleManager().getModule("ProcessRulesEngine"));
        const int ruleCount = rules ? static_cast<int>(rules->allRules().size()) : 0;
        QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
        const bool autoOptimize = s.value("autoOptimize", true).toBool();
        const double totalGB = ms.ullTotalPhys / 1.0e9;
        const double usedGB = (ms.ullTotalPhys - ms.ullAvailPhys) / 1.0e9;
        const double freeGB = ms.ullAvailPhys / 1.0e9;
        const double standbyGB = getStandbyMemorySize() / 1.0e9;
        const double compressedGB = getCompressedMemorySize() / 1.0e9;
        const double modifiedGB = getTotalModifiedMemory() / 1.0e9;
        const char* profileName = RAMFlux::Constants::ProfileNames[profileIdx];
        RAMFlux::Profiles::AutoProfileLearner profileLearner;
        profileLearner.load();
        const auto learnedProfiles = profileLearner.profiles();
        QJsonArray learnedNames;
        for(const auto& lp : learnedProfiles) {
            learnedNames.append(QString::fromStdString(lp.exeName));
        }
        const int pendingTransactions = static_cast<int>(
            RAMFlux::Core::TransactionJournal::load().size());
        if(opt.jsonReport) {
            QJsonObject out;
            out["version"] = RAMFlux::Constants::APP_VERSION;
            out["totalGB"] = totalGB;
            out["usedGB"] = usedGB;
            out["freeGB"] = freeGB;
            out["loadPct"] = static_cast<qint64>(ms.dwMemoryLoad);
            out["standbyGB"] = standbyGB;
            out["compressedGB"] = compressedGB;
            out["modifiedGB"] = modifiedGB;
            out["pressureScore"] = static_cast<qint64>(snap.pressureScore);
            out["activeProfile"] = profileIdx;
            out["profileName"] = QString::fromLatin1(profileName);
            out["autoOptimize"] = autoOptimize;
            out["heuristicsEnabled"] = heuristicsEnabled;
            out["rules"] = ruleCount;
            out["qosRules"] = qosRuleCount;
            out["qosEnabled"] = qosEnabled;
            out["learnedProfiles"] = static_cast<int>(learnedProfiles.size());
            out["learnedProfileNames"] = learnedNames;
            out["pendingTransactions"] = pendingTransactions;
            out["language"] = RAMFlux::I18n::TranslationManager::instance().currentLanguage();
            printJson(out);
        } else {
            fprintf(stdout, "RAMFlux %s status\n", RAMFlux::Constants::APP_VERSION);
            fprintf(stdout, "Memory: total %.2f GB, used %.2f GB (%llu%%), free %.2f GB\n",
                totalGB, usedGB, static_cast<unsigned long long>(ms.dwMemoryLoad), freeGB);
            fprintf(stdout, "Pages: standby %.2f GB, compressed %.2f GB, modified %.2f GB\n",
                standbyGB, compressedGB, modifiedGB);
            fprintf(stdout, "Pressure score: %llu\n", static_cast<unsigned long long>(snap.pressureScore));
            fprintf(stdout, "Profile: %s (%d)\n", profileName, profileIdx);
            fprintf(stdout, "Auto-Optimize: %s | AI heuristics: %s | Rules: %d | QoS: %d rules (%s)\n",
                autoOptimize ? "on" : "off", heuristicsEnabled ? "on" : "off",
                ruleCount, qosRuleCount, qosEnabled ? "enabled" : "disabled");
            fprintf(stdout, "Learned profiles: %llu | Transaction journal entries: %d | Language: %s\n",
                static_cast<unsigned long long>(learnedProfiles.size()), pendingTransactions,
                RAMFlux::I18n::TranslationManager::instance().currentLanguage().toUtf8().constData());
            fflush(stdout);
        }
        core.shutdown();
        return 0;
    }

    if(opt.reportOnce) {
        using namespace RAMFlux::NtApi;
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatusEx(&ms);
        PERFORMANCE_INFORMATION pi{};
        pi.cb = sizeof(pi);
        GetPerformanceInfo(&pi, sizeof(pi));
        auto pm = getPhysicalMemoryBreakdown();
        FILE* out = stdout;
        if(opt.jsonReport) {
            fprintf(out, "{\"totalGB\":%.2f,\"usedGB\":%.2f,\"freeGB\":%.2f,\"loadPct\":%llu,",
                ms.ullTotalPhys / 1.0e9, (ms.ullTotalPhys - ms.ullAvailPhys) / 1.0e9, ms.ullAvailPhys / 1.0e9,
                static_cast<unsigned long long>(ms.dwMemoryLoad));
            fprintf(out, "\"standbyGB\":%.2f,\"compressedGB\":%.2f,\"modifiedGB\":%.2f,",
                getStandbyMemorySize() / 1.0e9, getCompressedMemorySize() / 1.0e9, getTotalModifiedMemory() / 1.0e9);
            fprintf(out, "\"pages\":{\"total\":%llu,\"active\":%llu,\"standby\":%llu,\"modified\":%llu,\"free\":%llu,\"zero\":%llu,\"bad\":%llu}}\n",
                static_cast<unsigned long long>(pm.totalPages), static_cast<unsigned long long>(pm.activePages),
                static_cast<unsigned long long>(pm.standbyPages), static_cast<unsigned long long>(pm.modifiedPages),
                static_cast<unsigned long long>(pm.freePages), static_cast<unsigned long long>(pm.zeroPages),
                static_cast<unsigned long long>(pm.badPages));
        } else {
            fprintf(out, "=== RAMFlux Memory Report ===\n");
            fprintf(out, "Total:  %.2f GB\n", ms.ullTotalPhys / 1.0e9);
            fprintf(out, "Used:   %.2f GB  (%llu%%)\n", (ms.ullTotalPhys - ms.ullAvailPhys) / 1.0e9, static_cast<unsigned long long>(ms.dwMemoryLoad));
            fprintf(out, "Free:   %.2f GB\n", ms.ullAvailPhys / 1.0e9);
            fprintf(out, "Standby:   %.2f GB\n", getStandbyMemorySize() / 1.0e9);
            fprintf(out, "Modified:  %.2f GB\n", getTotalModifiedMemory() / 1.0e9);
            fprintf(out, "Compressed:%.2f GB\n", getCompressedMemorySize() / 1.0e9);
            fprintf(out, "--- Physical Pages ---\n");
            fprintf(out, "Active:  %llu\n", static_cast<unsigned long long>(pm.activePages));
            fprintf(out, "Standby: %llu\n", static_cast<unsigned long long>(pm.standbyPages));
            fprintf(out, "Modified:%llu\n", static_cast<unsigned long long>(pm.modifiedPages));
            fprintf(out, "Free:    %llu\n", static_cast<unsigned long long>(pm.freePages));
            fprintf(out, "Zero:    %llu\n", static_cast<unsigned long long>(pm.zeroPages));
            fprintf(out, "Bad:     %llu\n", static_cast<unsigned long long>(pm.badPages));
        }
        fflush(out);
        core.shutdown();
        return 0;
    }

    if(opt.headless) {
        Logger::instance().info("[RAMFlux] Running in headless mode (--headless)");
        std::signal(SIGINT, signalHandler);
        std::signal(SIGTERM, signalHandler);
        QTimer pollTimer;
        pollTimer.setInterval(500);
        QObject::connect(&pollTimer, &QTimer::timeout, [&]() {
            if(!g_running.load()) QApplication::quit();
        });
        pollTimer.start();
        app.exec();
    } else {
        markStartup("Creating MainWindow");
        RAMFlux::UI::MainWindow mainWindow;
        if(instanceServer) {
            QObject::connect(instanceServer, &QLocalServer::newConnection, &app, [instanceServer, &mainWindow]() {
                while(QLocalSocket* sock = instanceServer->nextPendingConnection()) {
                    sock->readAll();
                    sock->disconnectFromServer();
                    sock->deleteLater();
                }
                mainWindow.showNormal();
                mainWindow.raise();
                mainWindow.activateWindow();
            });
        }
        markStartup("MainWindow created");
        QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
        bool startMinimized = s.value("startMinimized", false).toBool();
        if(!startMinimized) {
            mainWindow.show();
        }
        markStartup("app.exec");
        app.exec();
    }
    core.shutdown();
    Logger::instance().info("[RAMFlux] Exiting");
    return 0;
}
