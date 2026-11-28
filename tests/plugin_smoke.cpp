#include <extdll.h>
#include <meta_api.h>
#include <signatures_template.h>
#include <asext_api.h>

#include "api/IEccoPlugin.h"
#include "meta_utility.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#ifndef _WIN32
#    include <dlfcn.h>
#endif

plugin_info_t  Plugin_info{};
mutil_funcs_t* gpMetaUtilFuncs = nullptr;
IMPORT_ASEXT_API_DEFINE()

namespace
{
int         g_errors           = 0;
int         g_loadASExtCalls   = 0;
void*       g_dependencyHandle = nullptr;
std::string g_mockGameDir;

void Check(bool condition, const char* message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

void Log(plid_t, const char*, ...) {}
void Error(plid_t, const char*, ...)
{
    ++g_errors;
}
void Alert(ALERT_TYPE, const char*, ...) {}

const char* GetGameInfo(plid_t, ginfo_t type)
{
    if (type == GINFO_GAMEDIR)
        return g_mockGameDir.c_str();
    return "";
}

int LoadPlugin(plid_t, const char* path, PLUG_LOADTIME now, void** handle)
{
    Check(PT_ANYTIME == now && 0 == std::strcmp(path, ASEXT_PLUGIN_PATH), "ASExt load request uses ASEXT_PLUGIN_PATH");
    ++g_loadASExtCalls;
    *handle = g_dependencyHandle;
    return *handle ? 0 : -1;
}

bool ImportASExt(void* asextHandle)
{
    IMPORT_ASEXT_API(asext);
    return true;
}

void* OpenLibrary(const char* path)
{
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(path));
#else
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
}

void* LookupSymbol(void* handle, const char* name)
{
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

void CloseLibrary(void* handle)
{
    if (!handle)
        return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}
} // namespace

int main(int argc, char** argv)
{
    Check(argc == 5 || argc == 6, "arguments: ecco base angelscript asext [tcl_runtime_dir]");
    const std::filesystem::path eccoPath        = argv[1];
    const std::filesystem::path basePath        = argv[2];
    const std::filesystem::path angelscriptPath = argv[3];
    const std::filesystem::path asextPath       = argv[4];

    // Prepare a clean mock game directory before Meta_Query caches GINFO_GAMEDIR.
    std::error_code       ec;
    std::filesystem::path mockRoot = std::filesystem::temp_directory_path(ec) / "ecco-plugin-smoke";
    std::filesystem::remove_all(mockRoot, ec);
    const std::filesystem::path extDir = mockRoot / "addons" / "ecco" / "extensions" / EccoMetaUtility::GetArchSubdir();
    std::filesystem::create_directories(extDir, ec);
    Check(!ec, "create mock extensions directory");
    std::filesystem::copy_file(basePath, extDir / basePath.filename(), std::filesystem::copy_options::overwrite_existing, ec);
    Check(!ec, "stage base extension");
    std::filesystem::copy_file(angelscriptPath, extDir / angelscriptPath.filename(), std::filesystem::copy_options::overwrite_existing, ec);
    Check(!ec, "stage angelscript extension");

    const bool hasTclRuntime = (argc == 6);
    if (hasTclRuntime)
    {
        const std::filesystem::path tclDst = mockRoot / "addons" / "ecco" / "tcl";
        std::filesystem::copy(argv[5], tclDst, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
        Check(!ec, "stage bundled Tcl 9.1 runtime");
    }
    g_mockGameDir = mockRoot.string();

    void* asext = OpenLibrary(asextPath.string().c_str());
    Check(nullptr != asext, "load actual ASExt dependency");
    Check(ImportASExt(asext), "resolve every SDK-required ASExt API export");

    void* baseLib = OpenLibrary(basePath.string().c_str());
    Check(nullptr != baseLib, "load base extension");
    using GetEccoPluginFn = IEccoPlugin* (*)();
    auto getBase          = reinterpret_cast<GetEccoPluginFn>(LookupSymbol(baseLib, "GetEccoPluginInstance"));
    Check(nullptr != getBase && nullptr != getBase(), "base exports GetEccoPluginInstance");
    Check(0 == std::strcmp("Base", getBase()->GetName()), "base extension reports Base name");

    void* asLib = OpenLibrary(angelscriptPath.string().c_str());
    Check(nullptr != asLib, "load angelscript extension");
    auto getAS = reinterpret_cast<GetEccoPluginFn>(LookupSymbol(asLib, "GetEccoPluginInstance"));
    Check(nullptr != getAS && nullptr != getAS(), "angelscript exports GetEccoPluginInstance");
    Check(0 == std::strcmp("AngelScript", getAS()->GetName()), "angelscript extension reports AngelScript name");

    void* handle = OpenLibrary(eccoPath.string().c_str());
    Check(nullptr != handle, "load actual Ecco plugin");
#ifdef _WIN32
    using GiveFunctions = void(WINAPI*)(enginefuncs_t*, globalvars_t*);
#else
    using GiveFunctions = void (*)(enginefuncs_t*, globalvars_t*);
#endif
    auto query  = reinterpret_cast<META_QUERY_FN>(LookupSymbol(handle, "Meta_Query"));
    auto attach = reinterpret_cast<META_ATTACH_FN>(LookupSymbol(handle, "Meta_Attach"));
    auto detach = reinterpret_cast<META_DETACH_FN>(LookupSymbol(handle, "Meta_Detach"));
    auto give   = reinterpret_cast<GiveFunctions>(LookupSymbol(handle, "GiveFnptrsToDll"));
    Check(query && attach && detach && give, "required exported entrypoints");

    enginefuncs_t engine{};
    engine.pfnAlertMessage = Alert;
    globalvars_t engineGlobals{};
    give(&engine, &engineGlobals);

    mutil_funcs_t utilities{};
    utilities.pfnLogConsole   = Log;
    utilities.pfnLogMessage   = Log;
    utilities.pfnLogError     = Error;
    utilities.pfnLogDeveloper = Log;
    utilities.pfnGetGameInfo  = GetGameInfo;
    utilities.pfnLoadPlugin   = LoadPlugin;
    gpMetaUtilFuncs           = &utilities;
    g_dependencyHandle        = asext;

    plugin_info_t* info = nullptr;
    for (const char* version : {"", "5:13", "5:16", "5:17", "6:18", "5:18x"})
        Check(FALSE == query(version, &info, &utilities), "reject incompatible Metamod interface");
    Check(TRUE == query(META_INTERFACE_VERSION, &info, &utilities), "accept Metamod 5:18 interface");
    Check(info && 0 == std::strcmp(META_INTERFACE_VERSION, info->ifvers), "report Metamod 5:18 interface");
    Check(PT_ANYTIME == info->loadable && PT_STARTUP == info->unloadable, "preserve lifecycle flags");

    META_FUNCTIONS  functions{};
    meta_globals_t  globals{};
    gamedll_funcs_t game{};
    Check(FALSE == attach(PT_STARTUP, &functions, nullptr, &game), "reject null globals");
    Check(FALSE == attach(PT_STARTUP, nullptr, &globals, &game), "reject null function table");

    if (hasTclRuntime)
    {
        Check(TRUE == attach(PT_STARTUP, &functions, &globals, &game), "attach Ecco with Tcl 9.1 runtime and arch extensions");
        Check(g_loadASExtCalls >= 1, "angelscript extension loaded ASExt via ASEXT_PLUGIN_PATH");
        Check(functions.pfnGetEntityAPI2 && functions.pfnGetEntityAPI2_Post && functions.pfnGetNewDLLFunctions && functions.pfnGetEngineFunctions && functions.pfnGetEngineFunctions_Post,
              "publish complete Ecco Metamod function table");

        DLL_FUNCTIONS dllHooks{};
        int           version = 0;
        Check(FALSE == functions.pfnGetEntityAPI2(&dllHooks, &version), "reject wrong entity API version");
        Check(INTERFACE_VERSION == version, "report entity API version");
        Check(TRUE == functions.pfnGetEntityAPI2(&dllHooks, &version), "provide entity API table");
        Check(nullptr != dllHooks.pfnGameInit && nullptr != dllHooks.pfnServerActivate, "publish entity hooks");
        Check(TRUE == functions.pfnGetEntityAPI2_Post(&dllHooks, &version), "provide post entity API table");

        NEW_DLL_FUNCTIONS newDllHooks{};
        version = 0;
        Check(FALSE == functions.pfnGetNewDLLFunctions(&newDllHooks, &version), "reject wrong new DLL API version");
        Check(NEW_DLL_FUNCTIONS_VERSION == version, "report new DLL API version");
        Check(TRUE == functions.pfnGetNewDLLFunctions(&newDllHooks, &version), "provide new DLL API table");
        Check(nullptr != newDllHooks.pfnCvarValue2, "publish CvarValue2 hook");

        enginefuncs_t engHooks{};
        version = 0;
        Check(FALSE == functions.pfnGetEngineFunctions(&engHooks, &version), "reject wrong engine API version");
        Check(ENGINE_INTERFACE_VERSION == version, "report engine API version");
        Check(TRUE == functions.pfnGetEngineFunctions(&engHooks, &version), "provide engine API table");
        Check(nullptr != engHooks.pfnMessageBegin && nullptr != engHooks.pfnChangeLevel, "publish engine hooks");
        Check(TRUE == functions.pfnGetEngineFunctions_Post(&engHooks, &version), "provide post engine API table");
        Check(nullptr != engHooks.pfnRegUserMsg, "publish post RegUserMsg hook");

        Check(TRUE == detach(PT_STARTUP, PNL_PLUGIN), "detach Ecco cleanly");
        Check(TRUE == attach(PT_STARTUP, &functions, &globals, &game), "reattach Ecco after destroying the Tcl interpreter");
        Check(TRUE == detach(PT_STARTUP, PNL_PLUGIN), "detach reattached Ecco cleanly");
    }

    CloseLibrary(handle);
    CloseLibrary(asLib);
    CloseLibrary(baseLib);
    CloseLibrary(asext);
    std::filesystem::remove_all(mockRoot, ec);
    std::puts("Ecco plugin ABI and runtime smoke passed.");
    return 0;
}
