# RAMFlux Plugin SDK

RAMFlux plugins are native Windows DLLs that implement the C++ ABI declared in
[`src/plugins/IPlugin.h`](../src/plugins/IPlugin.h). The export surface is two
extern "C" symbols:

```cpp
extern "C" __declspec(dllexport) RAMFlux::Plugins::IPlugin* createPlugin();
extern "C" __declspec(dllexport) void destroyPlugin(RAMFlux::Plugins::IPlugin* plugin);
```

## Contract

```cpp
struct PluginInfo {
    std::string name;
    std::string version;
    std::string description;
    std::string author;
};

class IPluginContext {
public:
    virtual void log(const char* message) = 0;
    virtual uint64_t getFreeMemoryBytes() = 0;
    virtual uint64_t getStandbyMemoryBytes() = 0;
    virtual double getDiskQueueLength() = 0;
    virtual uint64_t getTotalPhysicalMemory() = 0;
    virtual bool setProcessPriority(uint32_t pid, uint32_t priorityClass) = 0;
    virtual bool setProcessIoPriority(uint32_t pid, uint32_t priority) = 0;
    virtual uint32_t getProcessCount() = 0;
    virtual bool getProcessInfo(uint32_t index, uint32_t& pid,
        char* name, size_t nameSize, uint64_t& workingSet) = 0;
};

class IPlugin {
public:
    virtual PluginInfo info() const = 0;
    virtual bool initialize(IPluginContext* ctx) = 0;
    virtual void execute() = 0;
    virtual void shutdown() = 0;
};
```

`execute()` runs on a worker thread and is bounded by
`PluginManager::PLUGIN_TIMEOUT_MS` (5 seconds). It must be thread-safe, must not
block indefinitely and must not call back into `shutdown()`.

## Security and deployment

`PluginManager` only loads DLLs located directly inside the `plugins`
directory next to `RAMFlux.exe` (canonical path containment check, no
CWD-relative lookup). Each DLL must:

- be between 1 KB and 50 MB;
- have a valid Authenticode signature (`WinVerifyTrust`);
- be signed by the same publisher certificate as `RAMFlux.exe` when the
  application binary is signed (publisher pinning; unsigned development builds
  log a warning and allow local testing);
- export both `createPlugin` and `destroyPlugin`.

DLL dependencies are resolved with `LOAD_LIBRARY_SEARCH_SYSTEM32` and
`LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR`, so bundle any non-system runtime DLL next
to the plugin in `plugins\`.

## Building the example

The repository ships a complete example in
[`sdk/example/ExamplePlugin.cpp`](../sdk/example/ExamplePlugin.cpp). The main
CMake build compiles it as the `RamFluxExamplePlugin` shared library target and
the CI build validates the SDK contract on every push:

```powershell
cmake --build build2 --target RamFluxExamplePlugin
```

To deploy locally:

1. Create `<RAMFlux.exe dir>\plugins\` if it does not exist.
2. Copy the built DLL (e.g. `ramflux_example_plugin.dll`) into that folder.
3. Start RAMFlux. In development builds (unsigned `RAMFlux.exe`) the plugin is
   loaded with a logged warning; for release builds sign it with the same
   certificate used to sign `RAMFlux.exe`.

For a standalone build, compile `ExamplePlugin.cpp` as a C++20 DLL with
`src/` on the include path and `extern "C"` exports enabled, for example with
MinGW:

```powershell
g++ -std=c++20 -shared -I src sdk/example/ExamplePlugin.cpp \
    -o ramflux_example_plugin.dll
```

Log output from plugins appears in the RAMFlux console/log through
`IPluginContext::log`.
