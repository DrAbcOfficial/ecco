#include <unordered_map>

#include <extdll.h>

#include "meta_utility.h"

#include "Storage.h"
#include "timer/Timer.h"

using namespace EccoMetaUtility;

static std::unordered_map<std::string, CPlayerStorageItem*>                     s_mapPlayerStorage;
static std::unordered_map<std::string, CPlayerStorageItem::PendingSaveSnapshot> s_mapPendingSaves;

void StorageMapEndHandle()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlagSelf();
    }
    StorageFlushAllDirty();
    for (auto& pair : s_mapPlayerStorage)
    {
        auto* item = pair.second;
        if (item->IsDirty() && !item->HasPendingReadError())
        {
            s_mapPendingSaves[pair.first] = item->CaptureSaveSnapshot();
        }
        else if (!item->HasPendingReadError())
        {
            s_mapPendingSaves.erase(pair.first);
        }
        delete item;
    }
    s_mapPlayerStorage.clear();
}

void CleanPlayerLastCredits(edict_t* pent)
{
    if (pent)
    {
        auto item = GetPlayerStorageItem(pent);
        if (item)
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
        auto pendingIt = s_mapPendingSaves.find(steamid);
        if (pendingIt != s_mapPendingSaves.end())
        {
            const auto snapshot = pendingIt->second;
            s_mapPendingSaves.erase(pendingIt);
            if (CPlayerStorageItem::WriteSaveDataAtomically(snapshot.path, snapshot.data))
                pItem = new CPlayerStorageItem(pent);
            else
                pItem = new CPlayerStorageItem(pent, &snapshot);
        }
        else
        {
            pItem = new CPlayerStorageItem(pent);
        }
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
        if (item->IsDirty() && !item->HasPendingReadError())
        {
            s_mapPendingSaves[steamid] = item->CaptureSaveSnapshot();
        }
        else if (!item->HasPendingReadError())
        {
            s_mapPendingSaves.erase(steamid);
        }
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
        if (!pair.second->IsDirty() && !pair.second->HasPendingReadError())
        {
            s_mapPendingSaves.erase(pair.first);
        }
    }
    for (auto it = s_mapPendingSaves.begin(); it != s_mapPendingSaves.end();)
    {
        if (CPlayerStorageItem::WriteSaveDataAtomically(it->second.path, it->second.data))
            it = s_mapPendingSaves.erase(it);
        else
            ++it;
    }
}

size_t StoragePendingSaveCount()
{
    return s_mapPendingSaves.size();
}

void StorageServerActivateHandle()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlagSelf();
    }
}