#include <unordered_map>

#include <extdll.h>

#include "meta_utility.h"

#include "Storage.h"
#include "timer/Timer.h"

using namespace EccoMetaUtility;

static std::unordered_map<std::string, CPlayerStorageItem*> s_mapPlayerStorage;
// 离线待重试快照与待合并变更均按所属完整存档路径索引，避免切换 Path.Data 后旧目录数据串入新目录。
static std::unordered_map<std::string, CPlayerStorageItem::PendingSaveSnapshot> s_mapPendingSaves;
static std::unordered_map<std::string, CPlayerStorageItem::PendingMergeOps>     s_mapPendingMerges;

static void StashOfflineItemState(CPlayerStorageItem* item)
{
    if (!item)
        return;
    const std::string& path = item->GetStoragePath();
    if (path.empty())
        return;

    if (item->HasPendingReadError())
    {
        if (item->HasPendingMergeChanges())
        {
            const auto ops = item->CapturePendingMergeOps();
            auto       it  = s_mapPendingMerges.find(path);
            if (it != s_mapPendingMerges.end())
                it->second.Compose(ops);
            else
                s_mapPendingMerges.emplace(path, ops);
        }
        return;
    }

    if (item->IsDirty())
    {
        s_mapPendingSaves[path] = item->CaptureSaveSnapshot();
        s_mapPendingMerges.erase(path);
    }
    else
    {
        s_mapPendingSaves.erase(path);
        s_mapPendingMerges.erase(path);
    }
}

void StorageMapEndHandle()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlagSelf();
    }
    StorageFlushAllDirty();
    for (auto& pair : s_mapPlayerStorage)
    {
        StashOfflineItemState(pair.second);
        delete pair.second;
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
        // 只匹配当前生效目录对应的离线待重试项；若 Path.Data 已切换，旧目录条目留在离线队列独立冲刷回旧目录，
        // 确保无论旧目录此时是否可写，玩家在新目录重连时的行为完全一致。
        const std::string currentPath = CPlayerStorageItem::BuildStoragePath(steamid);
        auto              saveIt      = s_mapPendingSaves.find(currentPath);
        auto              mergeIt     = s_mapPendingMerges.find(currentPath);

        // 延迟的金币回调可能通过玩家实体查询存储；先注册对象，再加载和回放。
        pItem                       = new CPlayerStorageItem(pent);
        s_mapPlayerStorage[steamid] = pItem;
        if (saveIt != s_mapPendingSaves.end())
        {
            const auto snapshot = saveIt->second;
            s_mapPendingSaves.erase(saveIt);
            s_mapPendingMerges.erase(currentPath);
            if (CPlayerStorageItem::WriteSaveDataAtomically(snapshot.path, snapshot.data))
                pItem->Load();
            else
                pItem->Load(&snapshot);
        }
        else if (mergeIt != s_mapPendingMerges.end())
        {
            const auto pendingOps = mergeIt->second;
            s_mapPendingMerges.erase(mergeIt);
            pItem->Load(nullptr, &pendingOps);
        }
        else
        {
            pItem->Load();
        }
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
        StashOfflineItemState(item);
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
            const std::string& path = pair.second->GetStoragePath();
            s_mapPendingSaves.erase(path);
            s_mapPendingMerges.erase(path);
        }
    }
    for (auto it = s_mapPendingSaves.begin(); it != s_mapPendingSaves.end();)
    {
        if (CPlayerStorageItem::WriteSaveDataAtomically(it->second.path, it->second.data))
            it = s_mapPendingSaves.erase(it);
        else
            ++it;
    }
    for (auto it = s_mapPendingMerges.begin(); it != s_mapPendingMerges.end();)
    {
        CPlayerStorageItem::PendingSaveSnapshot fallback{};
        const auto                              res = CPlayerStorageItem::TryMergeAndSaveAtomically(it->second, &fallback);
        if (res == CPlayerStorageItem::MergeFlushResult::Saved)
        {
            it = s_mapPendingMerges.erase(it);
        }
        else if (res == CPlayerStorageItem::MergeFlushResult::MergedWriteFailed)
        {
            s_mapPendingSaves[fallback.path] = fallback;
            it                               = s_mapPendingMerges.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

size_t StoragePendingSaveCount()
{
    return s_mapPendingSaves.size() + s_mapPendingMerges.size();
}

void StorageServerActivateHandle()
{
    for (auto& pair : s_mapPlayerStorage)
    {
        pair.second->FlagSelf();
    }
}
