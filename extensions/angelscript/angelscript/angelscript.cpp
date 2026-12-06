#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <extdll.h>
#include <meta_api.h>
#include "angelscript.hpp"
#include "api/EccoObjectGeneration.h"
#include "api/IEccoPlugin.h"

extern IEccoScriptSystem* g_pScriptSystem;
extern IEccoFuncs* g_pEccoFuncs;

static EccoPlayerStorageGeneration s_playerGeneration = nullptr;
static EccoMenuGeneration s_menuGeneration = nullptr;

ECCO_API void SetEccoObjectGenerations(EccoPlayerStorageGeneration player, EccoMenuGeneration menu) {
	s_playerGeneration = player;
	s_menuGeneration = menu;
}

angelhook_t g_AngelHook;

template <typename T>
struct ReleaseASReference {
	void operator()(T* object) const noexcept { object->Release(); }
};

template <typename T>
using ScopedASReference = std::unique_ptr<T, ReleaseASReference<T>>;

template <typename T>
class ASRefCounted {
public:
	void AddRef() { ++m_refs; }
	void Release() {
		if (--m_refs == 0)
			delete static_cast<T*>(this);
	}

private:
	unsigned int m_refs = 1;
};

template <typename T>
class ASObjectHandle : public ASRefCounted<T> {
public:
	static T* Acquire(int index, std::uint64_t generation) {
		auto it = s_handles.find(generation);
		if (it != s_handles.end()) {
			it->second->AddRef();
			return it->second;
		}
		ScopedASReference<T> handle(new T(index, generation));
		s_handles.emplace(generation, handle.get());
		return handle.release();
	}

protected:
	ASObjectHandle(int index, std::uint64_t generation) : m_index(index), m_generation(generation) {}
	~ASObjectHandle() { s_handles.erase(m_generation); }

	int m_index;
	std::uint64_t m_generation;

private:
	inline static std::unordered_map<std::uint64_t, T*> s_handles;
};

class IASPlayerStorageItem : public ASObjectHandle<IASPlayerStorageItem> {
public:
	IASPlayerStorageItem(int index, std::uint64_t generation) : ASObjectHandle(index, generation) {}

	int GetCredits() const {
		auto* item = GetItem();
		return item ? item->GetCredits() : 0;
	}
	void SetCredits(int credits) {
		if (auto* item = GetItem())
			item->SetCredits(credits);
	}
	void AddCredits(int credits) {
		if (auto* item = GetItem())
			item->AddCredits(credits);
	}
	int GetAdminLevel() const {
		auto* item = GetItem();
		return item ? static_cast<int>(item->GetAdminLevel()) : 0;
	}
	void SetAdminLevel(int level) {
		if (auto* item = GetItem())
			item->SetAdminLevel(static_cast<ADMIN_LEVEL>(level));
	}
	void GetLangAS(CString* lang) {
		auto* item = GetItem();
		const char* value = item ? item->GetLang() : "";
		lang->assign(value, strlen(value));
	}
	void SetLangAS(CString* lang) {
		if (auto* item = GetItem())
			item->SetLang(lang->c_str());
	}

	void* GetPlayerAS() {
		auto* item = GetItem();
		auto* player = item ? item->GetPlayer() : nullptr;
		return player && g_pEccoFuncs->IsValidPlayer(player) ? player->pvPrivateData : nullptr;
	}

private:
	IPlayerStorageItem* GetItem() const {
		auto* item = g_pEccoFuncs->GetPlayerItem(m_index);
		return item && s_playerGeneration(item) == m_generation ? item : nullptr;
	}
};

class IASEccoBaseExcutor : public ASObjectHandle<IASEccoBaseExcutor> {
public:
	IASEccoBaseExcutor(int index, std::uint64_t generation) : ASObjectHandle(index, generation) {}

	void ASExcute(void* pPlayer, int selection) {
		auto* menu = GetMenu();
		if (!menu)
			return;
		edict_t* plr = g_pEccoFuncs->PrivateToEdict(pPlayer);
		if (!FNullEnt(plr))
			menu->Excute(plr, selection);
	}
	void ASGetDisplayNameRaw(CString* str, void* pPlyaer) {
		auto* menu = GetMenu();
		edict_t* plr = menu ? g_pEccoFuncs->PrivateToEdict(pPlyaer) : nullptr;
		const char* name = FNullEnt(plr) ? "" : menu->GetDisplayNameRaw(plr);
		str->assign(name, strlen(name));
	}
	void ASGetId(CString* str) {
		auto* menu = GetMenu();
		const char* id = menu ? menu->GetId() : "";
		str->assign(id, strlen(id));
	}
	unsigned int GetIndex() const { return static_cast<unsigned int>(m_index); }
	int GetCost() const {
		auto* menu = GetMenu();
		return menu ? menu->GetCost() : 0;
	}

private:
	IEccoBaseExcutor* GetMenu() const {
		auto* menu = g_pEccoFuncs->GetMenuExcutor(m_index);
		return menu && s_menuGeneration(menu) == m_generation ? menu : nullptr;
	}
};

static IASPlayerStorageItem* NewPlayerHandle(IPlayerStorageItem* item, int index) {
	return item && s_playerGeneration ? IASPlayerStorageItem::Acquire(index, s_playerGeneration(item)) : nullptr;
}

static IASEccoBaseExcutor* NewMenuHandle(IEccoBaseExcutor* menu) {
	return menu && s_menuGeneration ? IASEccoBaseExcutor::Acquire(static_cast<int>(menu->GetIndex()), s_menuGeneration(menu)) : nullptr;
}

void CallAngelScriptMenuHook(IEccoBaseExcutor* menu, void* player) {
	if (ScopedASReference<IASEccoBaseExcutor> handle(NewMenuHandle(menu)); handle) {
		AS_CALL(MenuExcuted, handle.get(), player);
	}
}

#pragma region TCL
class CTCLArgItem : public ASRefCounted<CTCLArgItem> {
public:
	int type;
	union {
		int intValue;
		double doubleValue;
		float floatValue;
		bool boolValue;
	};
	std::string stringValue;
	int GetType() const { return type; }
	int GetInt() const { return type == static_cast<int>(IEccoScriptSystem::ScriptArgType::Int) ? intValue : 0; }
	void GetString(CString* str) {
		if (type == static_cast<int>(IEccoScriptSystem::ScriptArgType::String))
			str->assign(stringValue.data(), stringValue.size());
	}
	double GetDouble() const { return type == static_cast<int>(IEccoScriptSystem::ScriptArgType::Double) ? doubleValue : 0.0; }
	float GetFloat() const { return type == static_cast<int>(IEccoScriptSystem::ScriptArgType::Float) ? floatValue : 0.0f; }
	bool GetBoolean() const { return type == static_cast<int>(IEccoScriptSystem::ScriptArgType::Boolean) ? boolValue : false; }
};
class CTCLArgList : public ASRefCounted<CTCLArgList> {
public:
	~CTCLArgList() {
		for (auto arg : m_aryArgs) {
			arg->Release();
		}
	}
	unsigned int GetSize() const {
		return static_cast<unsigned int>(m_aryArgs.size());
	}
	CTCLArgItem* GetItem(unsigned int index) const {
		if (index >= m_aryArgs.size())
			return nullptr;
		auto* item = m_aryArgs[index];
		item->AddRef();
		return item;
	}
	void Push(CTCLArgItem* item) {
		m_aryArgs.push_back(item);
	}
private:
	std::vector<CTCLArgItem*> m_aryArgs;
};

#pragma endregion


static EccoTranslationLookup s_lookupTranslation = nullptr;

ECCO_API void SetEccoTranslationLookup(EccoTranslationLookup lookup) {
	s_lookupTranslation = lookup;
}

class CEccoFunc{
private:
	struct as_tcl_funcs_s {
		std::string name;
		std::string args;
		std::string description;
		asIScriptFunction* asfunc = nullptr;
	};
	std::vector<as_tcl_funcs_s> as_tcl_funcs;
public:
	void CleanTCLFuncs() {
		for (auto& f : as_tcl_funcs) {
			g_pScriptSystem->RemoveCommand(f.name.c_str());
			//归还注册时 AddRef 的脚本函数引用
			if (f.asfunc)
				f.asfunc->Release();
		}
		as_tcl_funcs.clear();
	}
public:
	IASPlayerStorageItem* GetPlayerStorage(int index){
		if (index < 1 || index > gpGlobals->maxClients)
			return nullptr;
		return NewPlayerHandle(g_pEccoFuncs->GetPlayerItem(index), index);
	}
	IASPlayerStorageItem* GetPlayerStoragePrivate(void* player) {
		edict_t* plr = g_pEccoFuncs->PrivateToEdict(player);
		if (FNullEnt(plr))
			return nullptr;
		int index = ENTINDEX(plr);
		return GetPlayerStorage(index);
	}
	IASEccoBaseExcutor* GetMenuByIndex(int index) {
		return NewMenuHandle(g_pEccoFuncs->GetMenuExcutor(index));
	}

	void RegisterEccoScriptFunction(CString* name, CString* args, CString* description, aslScriptFunction* asfunc) {
		if (!name || !asfunc)
			return;
		const char* rawName = name->c_str();
		if (!rawName || rawName[0] == '\0')
			return;
		//同名重复注册时先注销旧条目，避免 TCL 命令表里泄漏旧 CScriptCmd
		UnregisterEccoScriptFunction(name);
		//传入的 funcdef 是借用引用：这里 AddRef 固定脚本函数生命周期，
		//否则注册方模块卸载后，TCL 命令执行 Prepare(as_func) 就是悬垂指针
		auto as_func = reinterpret_cast<asIScriptFunction*>(asfunc);
		as_func->AddRef();
		as_tcl_funcs.push_back(as_tcl_funcs_s{
			rawName,
			(args && args->c_str()) ? args->c_str() : "",
			(description && description->c_str()) ? description->c_str() : "",
			as_func,
		});
		const auto& entry = as_tcl_funcs.back();
		g_pScriptSystem->CreateCommand(entry.name.c_str(), entry.args.c_str(), entry.description.c_str(), [](IEccoScriptSystem* interp, int argc, IEccoScriptSystem::ScriptContent* const* argv, void* user_args) {
			using ArgType = IEccoScriptSystem::ScriptArgType;
			if (argc < 2 || argv[0]->type != ArgType::Int || argv[1]->type != ArgType::Int) {
				interp->ThrowError("Invalid Ecco callback arguments", "The first two arguments must be the player and menu integer indices");
				return IEccoScriptSystem::Result::Error;
			}
			int index = argv[0]->intValue;
			int menu_index = argv[1]->intValue;
			IPlayerStorageItem* item = g_pEccoFuncs->GetPlayerItem(index);
			IEccoBaseExcutor* menu = g_pEccoFuncs->GetMenuExcutor(menu_index);
			if (!item || !menu)
				return IEccoScriptSystem::Result::Error;
			
			//读取剩下的参数，并将其打包为参数列表传递
			asIScriptEngine* as_engine = ASEXT_GetScriptEngine ? ASEXT_GetScriptEngine() : nullptr;
			if (!as_engine && ASEXT_GetServerManager) {
				auto* serverManager = ASEXT_GetServerManager();
				as_engine = serverManager ? serverManager->GetScriptEngine() : nullptr;
			}
			if (!as_engine)
				return IEccoScriptSystem::Result::Error;
			ScopedASReference<IASPlayerStorageItem> playerHandle;
			ScopedASReference<IASEccoBaseExcutor> menuHandle;
			ScopedASReference<CTCLArgList> argList;
			// 先归还上下文，再释放参数句柄，保持上下文清理期间的引用有效。
			auto returnContext = [as_engine](asIScriptContext* ctx) noexcept { as_engine->ReturnContext(ctx); };
			std::unique_ptr<asIScriptContext, decltype(returnContext)> ctx(as_engine->RequestContext(), returnContext);
			if (!ctx)
				return IEccoScriptSystem::Result::Error;
			auto as_func = reinterpret_cast<asIScriptFunction*>(user_args);
			if (ctx->Prepare(as_func) < 0)
				return IEccoScriptSystem::Result::Error;
			playerHandle.reset(NewPlayerHandle(item, index));
			menuHandle.reset(NewMenuHandle(menu));
			if (!playerHandle || !menuHandle)
				return IEccoScriptSystem::Result::Error;
			argList.reset(new CTCLArgList());
			int remain_argc = argc - 2;
			for(int i = 0; i < remain_argc; i++) {
				ScopedASReference<CTCLArgItem> arg(new CTCLArgItem());
				switch (argv[i + 2]->type) {
				case IEccoScriptSystem::ScriptArgType::Int:
					arg->type = static_cast<int>(IEccoScriptSystem::ScriptArgType::Int);
					arg->intValue = argv[i + 2]->intValue;
					break;
				case IEccoScriptSystem::ScriptArgType::String:
					arg->type = static_cast<int>(IEccoScriptSystem::ScriptArgType::String);
					arg->stringValue = argv[i + 2]->strValue;
					break;
				case IEccoScriptSystem::ScriptArgType::Double:
					arg->type = static_cast<int>(IEccoScriptSystem::ScriptArgType::Double);
					arg->doubleValue = argv[i + 2]->doubleValue;
					break;
				case IEccoScriptSystem::ScriptArgType::Float:
					arg->type = static_cast<int>(IEccoScriptSystem::ScriptArgType::Float);
					arg->floatValue = argv[i + 2]->floatValue;
					break;
				case IEccoScriptSystem::ScriptArgType::Boolean:
					arg->type = static_cast<int>(IEccoScriptSystem::ScriptArgType::Boolean);
					arg->boolValue = argv[i + 2]->boolValue;
					break;
				default:
					arg->type = static_cast<int>(IEccoScriptSystem::ScriptArgType::Unknown);
					break;
				}
				argList->Push(arg.get());
				arg.release();
			}
			const bool finished = ctx->SetArgObject(0, playerHandle.get()) >= 0 &&
				ctx->SetArgObject(1, menuHandle.get()) >= 0 &&
				ctx->SetArgObject(2, argList.get()) >= 0 &&
				ctx->Execute() == asEXECUTION_FINISHED;
			const bool result = finished && ctx->GetReturnByte();
			if (!finished)
				return IEccoScriptSystem::Result::Error;
			interp->SetObjectResult(interp->NewBooleanObject(result));
			return IEccoScriptSystem::Result::OK;
			}, entry.asfunc);
	}
	void UnregisterEccoScriptFunction(CString* name) {
		if (!name || !name->c_str())
			return;
		const char* targetName = name->c_str();
		for (auto it = as_tcl_funcs.begin(); it != as_tcl_funcs.end(); ++it) {
			if (it->name == targetName) {
				g_pScriptSystem->RemoveCommand(it->name.c_str());
				//归还注册时 AddRef 的脚本函数引用
				if (it->asfunc)
					it->asfunc->Release();
				as_tcl_funcs.erase(it);
				break;
			}
		}
	}

	void GetTranslation(void* pPlayer, CString* code, CString* dest) {
		edict_t* pent = g_pEccoFuncs->PrivateToEdict(pPlayer);
		if (FNullEnt(pent) || !s_lookupTranslation)
			return;
		s_lookupTranslation(pent, code->c_str(), [](const char* text, size_t length, void* output) {
			static_cast<CString*>(output)->assign(text, length);
		}, dest);
	}
};
CEccoFunc g_pASEccoFunc;
void CleanASTCLFuncs() {
	g_pASEccoFunc.CleanTCLFuncs();
}

bool RegisterAngelScriptMethods(){
	return ASEXT_RegisterDocInitCallback([](CASDocumentation* pASDoc) {
		if (!g_bEccoAngelScriptActive)
			return;
		asSFuncPtr reg;
		ASEXT_RegisterObjectType(pASDoc, "Ecco player storage", "CEccoPlayerStorage", 0, asOBJ_REF);
		RegisteRefObject<IASPlayerStorageItem>(pASDoc, "CEccoPlayerStorage");
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get player credits", "CEccoPlayerStorage", "int GetCredits()", IASPlayerStorageItem, GetCredits, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Set player credits", "CEccoPlayerStorage", "void SetCredits(int credits)", IASPlayerStorageItem, SetCredits, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Add player credits", "CEccoPlayerStorage", "void AddCredits(int credits)", IASPlayerStorageItem, AddCredits, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get player language", "CEccoPlayerStorage", "void GetLang(string&out lang)", IASPlayerStorageItem, GetLangAS, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Set player language", "CEccoPlayerStorage", "void SetLang(string&in lang)", IASPlayerStorageItem, SetLangAS, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get player ecco admin level", "CEccoPlayerStorage", "int GetAdminLevel()", IASPlayerStorageItem, GetAdminLevel, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Set player ecco admin level", "CEccoPlayerStorage", "void SetAdminLevel(int level)", IASPlayerStorageItem, SetAdminLevel, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get player", "CEccoPlayerStorage", "CBasePlayer@ GetPlayer()", IASPlayerStorageItem, GetPlayerAS, asCALL_THISCALL);

		ASEXT_RegisterObjectType(pASDoc, "Ecco menu excutor", "CEccoMenuExcutor", 0, asOBJ_REF);
		RegisteRefObject<IASEccoBaseExcutor>(pASDoc, "CEccoMenuExcutor");
		REGISTE_OBJMETHODEX(reg, pASDoc, "Excute a ecco menu", "CEccoMenuExcutor", "void Excute(CBasePlayer@ pPlayer, int selection)", IASEccoBaseExcutor, ASExcute, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get display name to a player", "CEccoMenuExcutor", "void GetDisplayName(string& out display, CBasePlayer@ pPlayer)", IASEccoBaseExcutor, ASGetDisplayNameRaw, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get Id", "CEccoMenuExcutor", "void GetId(string& out id)", IASEccoBaseExcutor, ASGetId, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get Index", "CEccoMenuExcutor", "uint GetIndex()", IASEccoBaseExcutor, GetIndex, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get Cost", "CEccoMenuExcutor", "int GetCost()", IASEccoBaseExcutor, GetCost, asCALL_THISCALL);


		ASEXT_RegisterEnum(pASDoc, "TCL args Type", "TCLArgsType", 0);
		ASEXT_RegisterEnumValue(pASDoc, "Nothing or error type", "TCLArgsType", "Unknown", static_cast<int>(IEccoScriptSystem::ScriptArgType::Unknown));
		ASEXT_RegisterEnumValue(pASDoc, "Integer type", "TCLArgsType", "Int", static_cast<int>(IEccoScriptSystem::ScriptArgType::Int));
		ASEXT_RegisterEnumValue(pASDoc, "String type", "TCLArgsType", "String", static_cast<int>(IEccoScriptSystem::ScriptArgType::String));
		ASEXT_RegisterEnumValue(pASDoc, "Double type", "TCLArgsType", "Double", static_cast<int>(IEccoScriptSystem::ScriptArgType::Double));
		ASEXT_RegisterEnumValue(pASDoc, "Float type", "TCLArgsType", "Float", static_cast<int>(IEccoScriptSystem::ScriptArgType::Float));
		ASEXT_RegisterEnumValue(pASDoc, "Boolean type", "TCLArgsType", "Boolean", static_cast<int>(IEccoScriptSystem::ScriptArgType::Boolean));

		// 注册AS回调到TCL
		ASEXT_RegisterObjectType(pASDoc, "Ecco call arg class", "CTCLArgItem", 0, asOBJ_REF);
		RegisteRefObject<CTCLArgItem>(pASDoc, "CTCLArgItem");
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get argument type", "CTCLArgItem", "int GetType() const", CTCLArgItem, GetType, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get integer argument", "CTCLArgItem", "int GetInt() const", CTCLArgItem, GetInt, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get string argument", "CTCLArgItem", "void GetString(string&out str)", CTCLArgItem, GetString, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get double argument", "CTCLArgItem", "double GetDouble() const", CTCLArgItem, GetDouble, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get float argument", "CTCLArgItem", "float GetFloat() const", CTCLArgItem, GetFloat, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get boolean argument", "CTCLArgItem", "bool GetBoolean() const", CTCLArgItem, GetBoolean, asCALL_THISCALL);

		ASEXT_RegisterObjectType(pASDoc, "Ecco call arg list", "CTCLArgList", 0, asOBJ_REF);
		RegisteRefObject<CTCLArgList>(pASDoc, "CTCLArgList");
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get size", "CTCLArgList", "uint GetSize() const", CTCLArgList, GetSize, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get argument", "CTCLArgList", "CTCLArgItem@ GetItem(uint index) const", CTCLArgList, GetItem, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get argument", "CTCLArgList", "CTCLArgItem@ opIndex(uint index)", CTCLArgList, GetItem, asCALL_THISCALL);

		ASEXT_RegisterFuncDef(pASDoc, "Ecco menu func callback", "bool fnEccoFuncCallback(CEccoPlayerStorage@ const pPlayer, CEccoMenuExcutor@ const pItem, CTCLArgList@ const pParams)");

		ASEXT_RegisterObjectType(pASDoc, "Ecco functions", "CEccoFuncs", 0, asOBJ_REF | asOBJ_NOCOUNT);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get Ecco storage", "CEccoFuncs", "CEccoPlayerStorage@ GetEccoStorage(CBasePlayer@ pPlayer)", CEccoFunc, GetPlayerStoragePrivate, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get Ecco storage", "CEccoFuncs", "CEccoPlayerStorage@ GetEccoStorage(int player_index)", CEccoFunc, GetPlayerStorage, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get Ecco menu", "CEccoFuncs", "CEccoMenuExcutor@ GetMenuByIndex(int menu_index)", CEccoFunc, GetMenuByIndex, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Register Ecco script function", "CEccoFuncs", "void RegisterTCLFunction(string&in name, string&in args, string&in description, fnEccoFuncCallback@ func)", CEccoFunc, RegisterEccoScriptFunction, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Unregister Ecco script function", "CEccoFuncs", "void UnregisteTCLFunction(string&in name)", CEccoFunc, UnregisterEccoScriptFunction, asCALL_THISCALL);
		REGISTE_OBJMETHODEX(reg, pASDoc, "Get translation", "CEccoFuncs", "void GetTranslation(CBasePlayer@ pPlayer, string&in code, string&out translation)", CEccoFunc, GetTranslation, asCALL_THISCALL);

		ASEXT_RegisterGlobalProperty(pASDoc, "Ecco functions", "CEccoFuncs g_EccoFuncs", &g_pASEccoFunc);
	});
}

void RegisterAngelScriptHooks(){
	AS_CREATE_HOOK(PlayerCreditsChanged, "call before player credits changed", 
		"Player", "PlayerCreditsChanged", "CBasePlayer@ pPlayer, int oldCredits, int newCredits, int& out outCredits");
	AS_CREATE_HOOK(MenuExcuted, "call after menu excuted",
		"Menu", "MenuExcuted", "CEccoMenuExcutor@ pMenu, CBasePlayer@ pPlayer");
	AS_CREATE_HOOK(PlayerScoreToCredits, "call before player score to credits",
		"Player", "PlayerScoreToCredits", "CBasePlayer@ pPlayer, int score, int added, int& out newadded");
}
