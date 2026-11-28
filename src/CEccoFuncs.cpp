#include <algorithm>
#include <cstring>
#include <vector>
#include "menu/executor/CBaseEccoExecutor.h"

#include "storage/Storage.h"
#include "plugin/plugin_system.h"
#include "lang/lang.h"

#include "CEccoFuncs.h"

#include "meta_utility.h"

void CEccoFuncs::GetPlayerSteamId(edict_t* pent, char* dest)
{
    strcpy(dest, EccoMetaUtility::GetPlayerSteamId(pent).c_str());
}

edict_t* CEccoFuncs::GetPlayerBySteamId(const char* steamid)
{
    return EccoMetaUtility::GetPlayerBySteamId(steamid);
}

bool CEccoFuncs::IsValidPlayer(edict_t* pentPlayer)
{
    return EccoMetaUtility::IsValidPlayer(pentPlayer);
}

void CEccoFuncs::GetGameDir(char* dest)
{
    const char* temp = EccoMetaUtility::GetGameDir().data();
    strcpy(dest, temp);
}

void CEccoFuncs::FakeClientCommand(edict_t* pent, const char* cmd)
{
    EccoMetaUtility::FakeClientCommand(pent, cmd);
}

edict_t* CEccoFuncs::PrivateToEdict(void* pPrivate)
{
    return EccoMetaUtility::PrivateToEdict(pPrivate);
}

IPlayerStorageItem* CEccoFuncs::GetPlayerItem(int index)
{
    return GetPlayerStorageItem(INDEXENT(index));
}

IEccoBaseExcutor* CEccoFuncs::GetMenuExcutor(int index)
{
    extern std::vector<CBaseEccoExecutor*> g_aryEccoMenuExecutors;
    //索引来自脚本/插件输入，越界会读到野指针
    if (index < 0 || static_cast<size_t>(index) >= g_aryEccoMenuExecutors.size())
        return nullptr;
    return g_aryEccoMenuExecutors[index];
}

void CEccoFuncs::ClientPrintf(edict_t* target, unsigned int hud, const char* text)
{
    EccoMetaUtility::ClientPrintf(target, static_cast<EccoMetaUtility::ClientPrintTarget>(hud), text);
}

void CEccoFuncs::ClientPrintfAll(unsigned int hud, const char* text)
{
    EccoMetaUtility::ClientPrintfAll(static_cast<EccoMetaUtility::ClientPrintTarget>(hud), text);
}

void CEccoFuncs::AddHook(Hook_Type type, void* func)
{
    ::AddHook(type, func);
}

void CEccoFuncs::RemoveHook(Hook_Type type, void* func)
{
    ::RemoveHook(type, func);
}

void CEccoFuncs::GetTranslation(edict_t* pent, const char* code, char* dest)
{
    GetTranslationEx(pent, code, dest, ECCO_LEGACY_TRANSLATION_SIZE);
}

size_t CEccoFuncs::GetTranslationEx(edict_t* pent, const char* code, char* dest, size_t dest_size)
{
    const std::string text = ::GetTranslation(pent, std::string(code));
    if (dest && dest_size > 0)
    {
        const size_t copied = (std::min)(text.size(), dest_size - 1);
        memcpy(dest, text.data(), copied);
        dest[copied] = '\0';
    }
    return text.size();
}

CEccoFuncs g_pEccoFuncs;