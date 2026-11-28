#include <unordered_map>

#include <extdll.h>

#include "meta_utility.h"

#include "Storage.h"
#include "timer/Timer.h"

using namespace EccoMetaUtility;

static std::unordered_map<std::string, CPlayerStorageItem*> s_mapPlayerStorage;

void StorageMapEndHandle()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlagSelf();
    }
    StorageFlushAllDirty();
    for (auto& pair : s_mapPlayerStorage)
    {
        delete pair.second;
    }
    s_mapPlayerStorage.clear();
}

void CleanPlayerLastCredits(edict_t* pent)
{
    if (pent)
    {
        auto item = GetPlayerStorageItem(pent);
        item->CleanLastCredits();
    }
    else
    {
        for (auto& pair : s_mapPlayerStorage)
        {
            pair.second->CleanLastCredits();
        }
    }
}

void StorageClientPutinServerHandle(edict_t* pent)
{
    if (!pent)
        return;
    std::string         steamid = GetPlayerSteamId(pent);
    CPlayerStorageItem* pItem;
    if (s_mapPlayerStorage.find(steamid) == s_mapPlayerStorage.end())
    {
        pItem                       = new CPlayerStorageItem(pent);
        s_mapPlayerStorage[steamid] = pItem;
    }
    else
        pItem = s_mapPlayerStorage[steamid];
    pItem->FlagSelf();
}

void StorageClientDisconnectHandle(edict_t* pent)
{
    if (!IsValidPlayer(pent))
        return;
    std::string steamid = GetPlayerSteamId(pent);
    auto        it      = s_mapPlayerStorage.find(steamid);
    if (it != s_mapPlayerStorage.end())
    {
        auto item = it->second;
        item->FlagSelf();
        item->FlushData();
        delete item;
        s_mapPlayerStorage.erase(it);
    }
}

CPlayerStorageItem* GetPlayerStorageItem(edict_t* pent)
{
    if (!IsValidPlayer(pent))
        return nullptr;
    std::string steamid = GetPlayerSteamId(pent);
    auto        it      = s_mapPlayerStorage.find(steamid);
    if (it != s_mapPlayerStorage.end())
    {
        return it->second;
    }
    return nullptr;
}

void StorageFlushAllDirty()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlushData();
    }
}

void StorageServerActivateHandle()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlagSelf();
    }
}