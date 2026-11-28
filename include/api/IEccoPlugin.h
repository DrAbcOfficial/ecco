#pragma once
#include "IEccoScriptSystem.h"
#include "IEccoFuncs.h"
#include "IPlayerStorageItem.h"
#include "IEccoBaseExcutor.h"
#include <extdll.h>
#include <meta_api.h>

class IEccoPlugin
{
public:
    virtual const char* GetName() const        = 0;
    virtual const char* GetDescription() const = 0;
    virtual const char* GetVersion() const     = 0;
    virtual const char* GetAuthor() const      = 0;

    virtual void Query(IEccoScriptSystem* script_system, IEccoFuncs* ecco_funcs, enginefuncs_t* pengfuncsFromEngine, globalvars_t* pGlobals, meta_globals_t* penMetaGlobals, gamedll_funcs_t* penGamedllFuncs, mutil_funcs_t* penMetaUtilFuncs, plugin_info_t* pPluginInfo) = 0;
    virtual void Initialize()                                                                                                                                                                                                                                               = 0;
    virtual void Shutdown()                                                                                                                                                                                                                                                 = 0;
};

#ifdef _WIN32
#    define ECCO_API extern "C" __declspec(dllexport)
#else
#    define ECCO_API extern "C" __attribute__((visibility("default")))
#endif

extern plugin_info_t* gpPlugin_info; // master plugin info
#define MPLID gpPlugin_info

ECCO_API IEccoPlugin* GetEccoPluginInstance();

// Optional extension export. The text remains valid for the duration of the receiver call.
using EccoTranslationReceiver  = void (*)(const char* text, size_t length, void* userData);
using EccoTranslationLookup    = void (*)(edict_t* player, const char* key, EccoTranslationReceiver receiver, void* userData);
using EccoSetTranslationLookup = void (*)(EccoTranslationLookup lookup);
