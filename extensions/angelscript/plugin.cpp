#include "api/IEccoPlugin.h"

#include "signatures_template.h"
#include "angelscript/angelscript.hpp"

IMPORT_ASEXT_API_DEFINE()

//Ecco
IEccoFuncs* g_pEccoFuncs;
IEccoScriptSystem* g_pScriptSystem;
//HLSDK
enginefuncs_t g_engfuncs;
globalvars_t* gpGlobals;
//MetaAPI
meta_globals_t* gpMetaGlobals;		// metamod globals
gamedll_funcs_t* gpGamedllFuncs;	// gameDLL function tables
mutil_funcs_t* gpMetaUtilFuncs;		// metamod utility functions
plugin_info_t* gpPlugin_info;			// master plugin info

#define PLUGIN_VERSION __DATE__ "T" __TIME__

static void OnPlayerCreditsChanged(IPlayerStorageItem* player, int oldCredits, int &credits) {
    edict_t* plr = player->GetPlayer();
    if (!plr)
        return;
	int nCredits = credits;
    int newCredits = credits;
    AS_CALL(PlayerCreditsChanged, plr->pvPrivateData, oldCredits, nCredits, &newCredits);
	credits = newCredits;
}
static void OnPlayerScoreToCredits(IPlayerStorageItem* player, int score, int& added) {
    edict_t* plr = player->GetPlayer();
    if (!plr)
        return;
    int addedd = added;
    int newAdded = added;
    AS_CALL(PlayerScoreToCredits, plr->pvPrivateData, score, addedd, &newAdded);
    added = newAdded;
}
static void OnMenuExcuted(IEccoBaseExcutor* menu, IPlayerStorageItem* player) {
    edict_t* plr = player ? player->GetPlayer() : nullptr;
    if (!plr)
        return;
    CallAngelScriptMenuHook(menu, plr->pvPrivateData);
}

class CEccoPlugin : public IEccoPlugin {
	virtual const char* GetName() const { return "AngelScript"; };
	virtual const char* GetDescription() const { return "Angelscript interface"; }
	virtual const char* GetVersion() const { return PLUGIN_VERSION; };
	virtual const char* GetAuthor() const { return "Dr.Abc"; };

	bool ImportASAPI() {
		void* asextHandle = nullptr;
		LOAD_PLUGIN(MPLID, ASEXT_PLUGIN_PATH, PLUG_LOADTIME::PT_ANYTIME, &asextHandle);
		if (!asextHandle)
		{
			LOG_ERROR(MPLID, "asext dll handle not found!");
			return false;
		}
#undef PLID
#define PLID MPLID
		IMPORT_ASEXT_API(asext);
#undef PLID
#define PLID &Plugin_info
		return true;
	}
	virtual void Query(IEccoScriptSystem* script_system, IEccoFuncs* ecco_funcs,
		enginefuncs_t* pengfuncsFromEngine, globalvars_t* pGlobals,
		meta_globals_t* penMetaGlobals, gamedll_funcs_t* penGamedllFuncs, mutil_funcs_t* penMetaUtilFuncs,
		plugin_info_t* pPluginInfo) {
		g_pEccoFuncs = ecco_funcs;
		g_pScriptSystem = script_system;
		memcpy(&g_engfuncs, pengfuncsFromEngine, sizeof(enginefuncs_t));
		gpGlobals = pGlobals;
		gpMetaGlobals = penMetaGlobals;
		gpGamedllFuncs = penGamedllFuncs;
		gpMetaUtilFuncs = penMetaUtilFuncs;
		gpPlugin_info = pPluginInfo;
		if (ImportASAPI()) {
			RegisterAngelScriptMethods();
			RegisterAngelScriptHooks();
		}
	};
	virtual void Initialize(){
        g_pEccoFuncs->AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, (void*)&OnPlayerCreditsChanged);
		g_pEccoFuncs->AddHook(Hook_Type::ON_PLAYER_SCORE_TO_CREDITS, (void*)&OnPlayerScoreToCredits);
		g_pEccoFuncs->AddHook(Hook_Type::ON_MENU_EXCUTE, (void*)&OnMenuExcuted);
    };
	virtual void Shutdown() {
        extern void CleanASTCLFuncs();
        CleanASTCLFuncs();
    };
};
static CEccoPlugin s_EccoPluginInstance;

ECCO_API IEccoPlugin* GetEccoPluginInstance() {
	return &s_EccoPluginInstance;
}
