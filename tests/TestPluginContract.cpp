// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestPluginContract.h"
#include "plugins/IPlugin.h"
#include <QTest>
#include <type_traits>

using namespace RAMFlux::Plugins;

namespace {
class StubContext final : public IPluginContext {
public:
    void log(const char*) override {}
    uint64_t getFreeMemoryBytes() override { return 0; }
    uint64_t getStandbyMemoryBytes() override { return 0; }
    double getDiskQueueLength() override { return 0.0; }
    uint64_t getTotalPhysicalMemory() override { return 0; }
    bool setProcessPriority(uint32_t, uint32_t) override { return false; }
    bool setProcessIoPriority(uint32_t, uint32_t) override { return false; }
    uint32_t getProcessCount() override { return 0; }
    bool getProcessInfo(uint32_t, uint32_t&, char*, size_t, uint64_t&) override { return false; }
};

class StubPlugin final : public IPlugin {
public:
    PluginInfo info() const override {
        return PluginInfo{"stub", "1.0.0", "test", "test"};
    }
    bool initialize(IPluginContext* ctx) override { m_ctx = ctx; return m_ctx != nullptr; }
    void execute() override { ++m_executed; }
    void shutdown() override { m_ctx = nullptr; }
    int executed() const { return m_executed; }
private:
    IPluginContext* m_ctx{nullptr};
    int m_executed{0};
};
} // namespace

void TestPluginContract::testAbiContract() {
    QCOMPARE(QString(CREATE_PLUGIN_SYM), QStringLiteral("createPlugin"));
    QCOMPARE(QString(DESTROY_PLUGIN_SYM), QStringLiteral("destroyPlugin"));
    static_assert(std::is_same_v<CreatePluginFn, IPlugin* (*)()>);
    static_assert(std::is_same_v<DestroyPluginFn, void (*)(IPlugin*)>);

    StubContext ctx;
    StubPlugin plugin;
    QCOMPARE(plugin.info().name, std::string("stub"));
    QVERIFY(plugin.initialize(&ctx));
    plugin.execute();
    plugin.execute();
    QCOMPARE(plugin.executed(), 2);
    plugin.shutdown();
    CreatePluginFn create = []() -> IPlugin* { return new StubPlugin(); };
    DestroyPluginFn destroy = [](IPlugin* p) { delete p; };
    IPlugin* instance = create();
    QVERIFY(instance != nullptr);
    QCOMPARE(instance->info().version, std::string("1.0.0"));
    destroy(instance);
}
