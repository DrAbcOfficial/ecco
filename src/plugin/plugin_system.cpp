#include <vector>
#include <filesystem>

#include "api/IEccoPlugin.h"
#include "scripts/script_system.h"
#include "scripts/CEccoScriptSystem.h"
#include "CEccoFuncs.h"

#include "plugin_system.h"

#include "meta_utility.h"


std::vector<IEccoPlugin*> g_aryPlugins;
static std::vector<void*> g_aryPluginHandles;

void CallPluginQuery()
{
    extern CEccoFuncs g_pEccoFuncs;
    for (IEccoPlugin* plugin : g_aryPlugins)
    {
        plugin->Query(GetEccoScriptSystem(), &g_pEccoFuncs, &g_engfuncs, gpGlobals, gpMetaGlobals, gpGamedllFuncs, gpMetaUtilFuncs, &Plugin_info);
    }
}
void CallPluginInit()
{
    extern CEccoFuncs g_pEccoFuncs;
    for (IEccoPlugin* plugin : g_aryPlugins)
    {
        plugin->Initialize();
    }
}

void LoadPlugins()
{
    std::filesystem::path baseDir(EccoMetaUtility::GetGameDir());
    baseDir /= "addons/ecco/extensions";
    std::filesystem::path pluginDir = baseDir / EccoMetaUtility::GetArchSubdir();
    if (!std::filesystem::is_directory(pluginDir))
    {
        pluginDir = baseDir;
    }
    if (!std::filesystem::is_directory(pluginDir))
        return;
    for (const auto& entry : std::filesystem::directory_iterator(pluginDir))
    {
        if (!entry.is_regular_file())
            continue;
#ifdef _WIN32
        if (entry.path().extension() != ".dll")
        {
            continue;
        }
#else
        if (entry.path().extension() != ".so")
        {
            continue;
        }
#endif
        void* handle = nullptr;
#ifdef _WIN32
        handle = LoadLibraryW(entry.path().c_str());
#else
        handle = dlopen(entry.path().string().c_str(), RTLD_LAZY);
#endif
        if (!handle)
            continue;
        IEccoPlugin* (*GetEccoPluginInstance)() = nullptr;
#ifdef _WIN32
        GetEccoPluginInstance = reinterpret_cast<IEccoPlugin* (*)()>(
            GetProcAddress(static_cast<HMODULE>(handle), "GetEccoPluginInstance"));
#else
        GetEccoPluginInstance = reinterpret_cast<IEccoPlugin* (*)()>(
            dlsym(handle, "GetEccoPluginInstance"));
#endif
        if (GetEccoPluginInstance)
        {
            IEccoPlugin* plugin = GetEccoPluginInstance();
            if (plugin)
            {
                g_aryPlugins.push_back(plugin);
                g_aryPluginHandles.push_back(handle);
                continue;
            }
        }
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(handle));
#else
        dlclose(handle);
#endif
    }
}

bool CanUnloadPlugins(bool forced)
{
    using CanUnload = bool (*)(bool);
    bool canUnload  = true;
    for (void* handle : g_aryPluginHandles)
    {
#ifdef _WIN32
        auto check = reinterpret_cast<CanUnload>(GetProcAddress(static_cast<HMODULE>(handle), "EccoExtensionCanUnload"));
#else
        auto check = reinterpret_cast<CanUnload>(dlsym(handle, "EccoExtensionCanUnload"));
#endif
        if (check && !check(forced))
            canUnload = false;
    }
    return canUnload;
}

void UnloadPlugins()
{
    BeginScriptSystemShutdown();
    for (IEccoPlugin* plugin : g_aryPlugins)
    {
        plugin->Shutdown();
    }
    g_aryPlugins.clear();
    ShutdownScriptSystem();
    for (void* handle : g_aryPluginHandles)
    {
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(handle));
#else
        dlclose(handle);
#endif
    }
    g_aryPluginHandles.clear();
}
