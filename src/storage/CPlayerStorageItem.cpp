#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>

#include "CPlayerStorageItem.h"
#include "ScopedFile.h"
#include "config/CConfig.h"
#include "plugin/plugin_system.h"
#include "lang/lang.h"

#include "meta_utility.h"

#undef read
#undef close
#undef write

using namespace EccoMetaUtility;

namespace
{
constexpr unsigned long long kKnownStorageFlagsMask =
    static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_SERIES_END) |
    static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT);

std::atomic<std::uint64_t> s_tempFileSeq{0};

bool HasNullTerminator(const char* buffer, size_t size)
{
    return std::memchr(buffer, '\0', size) != nullptr;
}

std::int64_t SaturatingAddInt64(std::int64_t base, std::int64_t delta)
{
    if (delta > 0 && base > (std::numeric_limits<std::int64_t>::max)() - delta)
        return (std::numeric_limits<std::int64_t>::max)();
    if (delta < 0 && base < (std::numeric_limits<std::int64_t>::min)() - delta)
        return (std::numeric_limits<std::int64_t>::min)();
    return base + delta;
}

// 在浮点域完成有限性与目标范围检查后再转换，避免超大倍率或非有限数转整数触发未定义行为。
std::int64_t SafeDoubleToInt64Clamped(double value, std::int64_t minVal, std::int64_t maxVal)
{
    if (std::isnan(value))
        return 0;
    if (value >= static_cast<double>(maxVal))
        return maxVal;
    if (value <= static_cast<double>(minVal))
        return minVal;
    return static_cast<std::int64_t>(value);
}
} // namespace

int CPlayerStorageItem::ClampCredits(std::int64_t credits)
{
    return static_cast<int>(std::clamp<std::int64_t>(credits, kMinCredits, kMaxCredits));
}

void CPlayerStorageItem::CreditTransform::Reset()
{
    lo       = kMinCredits;
    hi       = kMaxCredits;
    shift    = 0;
    modified = false;
}

void CPlayerStorageItem::CreditTransform::ComposeSet(int value)
{
    const int clamped = ClampCredits(value);
    lo                = clamped;
    hi                = clamped;
    shift             = 0;
    modified          = true;
}

void CPlayerStorageItem::CreditTransform::ComposeAdd(std::int64_t delta)
{
    const int nextLo = ClampCredits(static_cast<std::int64_t>(lo) + delta);
    const int nextHi = ClampCredits(static_cast<std::int64_t>(hi) + delta);
    lo               = nextLo;
    hi               = nextHi;
    if (lo == hi)
        shift = 0;
    else
        shift = SaturatingAddInt64(shift, delta);
    modified = true;
}

void CPlayerStorageItem::CreditTransform::Compose(const CreditTransform& next)
{
    if (!next.modified)
        return;
    if (!modified)
    {
        *this = next;
        return;
    }
    if (next.lo == next.hi)
    {
        lo       = next.lo;
        hi       = next.hi;
        shift    = 0;
        modified = true;
        return;
    }
    const std::int64_t shiftedLo = SaturatingAddInt64(static_cast<std::int64_t>(lo), next.shift);
    const std::int64_t shiftedHi = SaturatingAddInt64(static_cast<std::int64_t>(hi), next.shift);
    lo                           = static_cast<int>(std::clamp<std::int64_t>(shiftedLo, next.lo, next.hi));
    hi                           = static_cast<int>(std::clamp<std::int64_t>(shiftedHi, next.lo, next.hi));
    if (lo == hi)
        shift = 0;
    else
        shift = SaturatingAddInt64(shift, next.shift);
    modified = true;
}

int CPlayerStorageItem::CreditTransform::Apply(int baseCredits) const
{
    const int clampedBase = ClampCredits(baseCredits);
    if (!modified)
        return clampedBase;
    if (lo == hi)
        return lo;
    const std::int64_t shifted = SaturatingAddInt64(static_cast<std::int64_t>(clampedBase), shift);
    return static_cast<int>(std::clamp<std::int64_t>(shifted, lo, hi));
}

void CPlayerStorageItem::PendingMergeOps::Compose(const PendingMergeOps& next)
{
    for (auto change : next.hookedChanges)
    {
        credits.Compose(change.preceding);
        change.preceding = credits;
        hookedChanges.push_back(change);
        credits.Reset();
    }
    credits.Compose(next.credits);
    if (next.hasLangSet)
    {
        hasLangSet = true;
        memcpy(lang, next.lang, sizeof(lang));
    }
    if (next.hasAdminSet)
    {
        hasAdminSet = true;
        adminLevel  = next.adminLevel;
    }
    if (next.hasFlagOverrides)
    {
        hasFlagOverrides       = true;
        flagDeleteOnDisconnect = next.flagDeleteOnDisconnect;
        flagDeleteOnSeriesEnd  = next.flagDeleteOnSeriesEnd;
    }
}

std::string CPlayerStorageItem::BuildStoragePath(const std::string& steamId)
{
    char safeSteamId[sizeof(save_data_t::SteamId)]{};
    strncpy(safeSteamId, steamId.c_str(), sizeof(safeSteamId) - 1);
    safeSteamId[sizeof(safeSteamId) - 1] = '\0';

    std::filesystem::path storagePath(GetGameDir());
    storagePath /= "addons/ecco/";
    storagePath /= GetEccoConfig()->Path.Data;
    std::error_code ec;
    const auto      directory = std::filesystem::weakly_canonical(storagePath, ec);
    if (!ec)
        storagePath = directory;
    return (storagePath / safeSteamId).lexically_normal().make_preferred().string();
}

void CPlayerStorageItem::ApplyDeferredOpsToRecord(save_data_t& record, const PendingMergeOps& ops, CPlayerStorageItem* player)
{
    const bool shouldResetScore =
        ((record.Flags & static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_SERIES_END)) != 0 && !ops.entryIsSeriesMap) ||
        ((record.Flags & static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT)) != 0);
    if (shouldResetScore)
    {
        record.Credits = ClampCredits(ops.startScore);
        if (!ops.entryIsSeriesMap)
            record.Flags &= ~static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_SERIES_END);
        record.Flags &= ~static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT);
    }

    for (const auto& change : ops.hookedChanges)
    {
        record.Credits = change.preceding.Apply(record.Credits);
        int target     = change.absolute ? ClampCredits(change.amount) : ClampCredits(static_cast<std::int64_t>(record.Credits) + change.amount);
        if (player)
            Call_OnPlayerCreditsChanged(player, record.Credits, target);
        record.Credits = ClampCredits(target);
    }
    record.Credits = ops.credits.Apply(record.Credits);

    if (ops.hasLangSet)
    {
        memcpy(record.Lang, ops.lang, sizeof(record.Lang));
        record.Lang[sizeof(record.Lang) - 1] = '\0';
    }
    if (ops.hasAdminSet)
    {
        record.Admin = ops.adminLevel;
    }
    if (ops.hasFlagOverrides)
    {
        if (ops.flagDeleteOnDisconnect)
            record.Flags |= static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT);
        else
            record.Flags &= ~static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT);

        if (ops.flagDeleteOnSeriesEnd)
            record.Flags |= static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_SERIES_END);
        else
            record.Flags &= ~static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_SERIES_END);
    }
}

CPlayerStorageItem::MergeFlushResult CPlayerStorageItem::TryMergeAndSaveAtomically(const PendingMergeOps& pending, PendingSaveSnapshot* outFallbackSnapshot)
{
    // 回调需要有效的玩家对象，留到重连时按原交易顺序执行。
    if (!pending.hookedChanges.empty())
        return MergeFlushResult::RetryReadLater;
    save_data_t      record{};
    const ReadResult readRes = ReadDataFromPath(pending.path, pending.steamId, record);
    if (readRes == ReadResult::IoError)
        return MergeFlushResult::RetryReadLater;

    if (readRes != ReadResult::Ok)
    {
        record = save_data_t{};
        strncpy(record.SteamId, pending.steamId.c_str(), sizeof(record.SteamId) - 1);
        record.SteamId[sizeof(record.SteamId) - 1] = '\0';
        record.Credits                             = ClampCredits(pending.startScore);
        record.Admin                               = static_cast<short>(ADMIN_LEVEL::NONE);
        record.Flags                               = static_cast<unsigned long long>(STORAGE_FLAGS::NONE);
    }

    ApplyDeferredOpsToRecord(record, pending);
    if (WriteSaveDataAtomically(pending.path, record))
        return MergeFlushResult::Saved;

    if (outFallbackSnapshot)
    {
        outFallbackSnapshot->path = pending.path;
        outFallbackSnapshot->data = record;
    }
    return MergeFlushResult::MergedWriteFailed;
}

bool CPlayerStorageItem::WriteSaveDataAtomically(const std::string& path, const save_data_t& data)
{
    if (path.empty())
    {
        LOG_ERROR(PLID, "Failed to save player storage: storage path is empty");
        return false;
    }

    const std::filesystem::path targetPath(path);
    std::error_code             ec;
    if (targetPath.has_parent_path())
    {
        std::filesystem::create_directories(targetPath.parent_path(), ec);
        if (ec)
        {
            LOG_ERROR(PLID, "Failed to create storage directory for '%s': %s", path.c_str(), ec.message().c_str());
            return false;
        }
    }

    const std::filesystem::path tempPath(path + ".tmp." + std::to_string(++s_tempFileSeq));
    {
        errno = 0;
        ScopedFileWrite file(tempPath.string(), std::ios::binary | std::ios::trunc);
        if (!file.is_open())
        {
            LOG_ERROR(PLID, "Failed to open temporary player storage '%s' for writing: %s", tempPath.string().c_str(), std::strerror(errno));
            return false;
        }

        file.get().write(reinterpret_cast<const char*>(&data), sizeof(data));
        file.get().flush();
        const bool writeOk = file.good();
        file.get().close();
        const bool closeOk = !file.get().fail() && !file.get().bad();
        if (!writeOk || !closeOk)
        {
            const int writeErr = errno;
            LOG_ERROR(PLID, "Failed to write temporary player storage '%s': %s", tempPath.string().c_str(), std::strerror(writeErr));
            std::error_code removeEc;
            std::filesystem::remove(tempPath, removeEc);
            return false;
        }
    }

#ifdef _WIN32
    if (!MoveFileExW(tempPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        const DWORD lastError = GetLastError();
        LOG_ERROR(PLID, "Failed to replace player storage '%s' atomically (Win32 error %lu)", path.c_str(), static_cast<unsigned long>(lastError));
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        return false;
    }
#else
    std::error_code renameEc;
    std::filesystem::rename(tempPath, targetPath, renameEc);
    if (renameEc)
    {
        LOG_ERROR(PLID, "Failed to replace player storage '%s' atomically: %s", path.c_str(), renameEc.message().c_str());
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        return false;
    }
#endif
    return true;
}

CPlayerStorageItem::save_data_t CPlayerStorageItem::DefaultSaveData(const std::string& steamId, int startScore)
{
    save_data_t data{};
    strncpy(data.SteamId, steamId.c_str(), sizeof(data.SteamId) - 1);
    data.Credits = ClampCredits(startScore);
    data.Admin   = static_cast<short>(ADMIN_LEVEL::NONE);
    data.Flags   = static_cast<unsigned long long>(STORAGE_FLAGS::NONE);
    return data;
}

void CPlayerStorageItem::ApplyPostLoadResetIfNeeded(int startScore)
{
    extern bool g_bIsSeriesMap;
    // 检查是否应该重置分数
    // 如果有 DELETE_WHEN_SERIES_END 标志但当前不是系列图，说明系列图已结束，应该重置
    const bool shouldResetScore =
        (TestFlags(STORAGE_FLAGS::DELETE_WHEN_SERIES_END) && !g_bIsSeriesMap) ||
        (TestFlags(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT));
    if (!shouldResetScore)
        return;

    SetCredits(startScore);
    // 重置分数后清除 DELETE_WHEN_SERIES_END 标志，避免重复重置
    if (TestFlags(STORAGE_FLAGS::DELETE_WHEN_SERIES_END) && !g_bIsSeriesMap)
    {
        SetFlags(STORAGE_FLAGS::DELETE_WHEN_SERIES_END, false);
    }
    // 如果重置了分数，也需要清除 DELETE_WHEN_DISCONNECT 标志
    if (TestFlags(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT))
    {
        SetFlags(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT, false);
    }
}

void CPlayerStorageItem::Load(const PendingSaveSnapshot* pendingSnapshot, const PendingMergeOps* pendingMerge)
{
    extern bool       g_bIsSeriesMap;
    const std::string steamId    = GetPlayerSteamId(m_pPlayer);
    const int         startScore = ClampCredits(GetEccoConfig()->PlayerStartScore);
    m_saveData                   = DefaultSaveData(steamId, startScore);

    m_szStoragePath                        = BuildStoragePath(steamId);
    const std::filesystem::path storageDir = std::filesystem::path(m_szStoragePath).parent_path();
    if (!storageDir.empty() && !std::filesystem::exists(storageDir))
    {
        std::error_code ec;
        std::filesystem::create_directories(storageDir, ec);
    }

    m_deferredOps                  = PendingMergeOps{};
    m_deferredOps.path             = m_szStoragePath;
    m_deferredOps.steamId          = m_saveData.SteamId;
    m_deferredOps.startScore       = startScore;
    m_deferredOps.entryIsSeriesMap = g_bIsSeriesMap;

    if (pendingSnapshot)
    {
        m_saveData         = pendingSnapshot->data;
        m_saveData.Credits = ClampCredits(m_saveData.Credits);
        if (m_saveData.SteamId[0] == '\0')
        {
            strncpy(m_saveData.SteamId, steamId.c_str(), sizeof(m_saveData.SteamId) - 1);
            m_saveData.SteamId[sizeof(m_saveData.SteamId) - 1] = '\0';
        }
        ApplyPostLoadResetIfNeeded(startScore);
        FlagSelf();
        m_bDirty = true;
        SaveData();
        return;
    }

    const ReadResult readResult = ReadData();
    if (readResult == ReadResult::Ok)
    {
        if (pendingMerge)
        {
            m_deferredOps = *pendingMerge;
            m_bReadFailed = true;
            ReplayDeferredOps(m_saveData, true);
        }
        ApplyPostLoadResetIfNeeded(startScore);
        FlagSelf();
        // 更新后的标志需要保存
        SaveData();
    }
    else if (readResult == ReadResult::IoError)
    {
        // 读取发生 I/O 失败时保留原文件，阻止用默认状态覆盖磁盘上的有效存档，待恢复可读后重试。
        m_saveData    = DefaultSaveData(steamId, startScore);
        m_bReadFailed = true;
        m_bDirty      = false;
        if (pendingMerge)
        {
            m_deferredOps      = *pendingMerge;
            m_deferredOps.path = m_szStoragePath;
            // 在内存中先反映已有待合并操作对默认基线的影响，确保在线读取方法返回合理值。
            ApplyDeferredOpsToRecord(m_saveData, m_deferredOps);
            ApplyPostLoadResetIfNeeded(startScore);
            m_bDirty = m_deferredOps.HasAnyChange();
        }
    }
    else
    {
        // 文件不存在或内容校验损坏：使用默认新玩家状态并落盘。
        m_saveData = DefaultSaveData(steamId, startScore);
        if (pendingMerge)
        {
            m_deferredOps = *pendingMerge;
            m_bReadFailed = true;
            ReplayDeferredOps(m_saveData, true);
            ApplyPostLoadResetIfNeeded(startScore);
        }
        FlagSelf();
        SaveData();
    }
}

int CPlayerStorageItem::GetCredits() const
{
    return m_saveData.Credits;
}

const char* CPlayerStorageItem::GetSteamId() const
{
    return m_saveData.SteamId;
}

const char* CPlayerStorageItem::GetName() const
{
    return STRING(VARS(m_pPlayer)->netname);
}

void CPlayerStorageItem::ApplyCredits(int amount, bool isAbsoluteSet)
{
    int clampedTarget = ClampCredits(isAbsoluteSet ? amount : static_cast<std::int64_t>(m_saveData.Credits) + amount);
    if (m_bReadFailed)
    {
        if (HasPlayerCreditsChangedHooks())
        {
            m_deferredOps.hookedChanges.push_back({m_deferredOps.credits, isAbsoluteSet, amount});
            m_deferredOps.credits.Reset();
        }
        else if (isAbsoluteSet)
        {
            m_deferredOps.credits.ComposeSet(clampedTarget);
        }
        else
        {
            m_deferredOps.credits.ComposeAdd(amount);
        }
    }
    else
    {
        Call_OnPlayerCreditsChanged(this, m_saveData.Credits, clampedTarget);
    }
    m_saveData.Credits = ClampCredits(clampedTarget);
    MarkDirty();
}

void CPlayerStorageItem::SetCredits(int ulCredits)
{
    ApplyCredits(ulCredits, true);
}

void CPlayerStorageItem::AddCredits(int ulCredits)
{
    ApplyCredits(ulCredits, false);
}

bool CPlayerStorageItem::TryResolvePendingRead()
{
    if (!m_bReadFailed)
        return true;

    save_data_t      baseline{};
    const ReadResult readResult = ReadDataFromPath(m_szStoragePath, m_deferredOps.steamId, baseline);
    if (readResult == ReadResult::IoError)
        return false;
    if (readResult != ReadResult::Ok)
        baseline = DefaultSaveData(m_deferredOps.steamId, m_deferredOps.startScore);
    ReplayDeferredOps(baseline, readResult != ReadResult::Ok || m_deferredOps.HasAnyChange());
    FlagSelf();
    return true;
}

void CPlayerStorageItem::ReplayDeferredOps(const save_data_t& baseline, bool dirty)
{
    // 回调看到正在回放的余额。若宿主中止，恢复在线状态并保留整批操作供下次重试。
    struct ReplayGuard
    {
        CPlayerStorageItem& item;
        save_data_t         previousData;
        bool                previousDirty;
        bool                committed = false;

        ~ReplayGuard()
        {
            item.m_bReplayingDeferredOps = false;
            if (!committed)
            {
                item.m_saveData    = previousData;
                item.m_bDirty      = previousDirty;
                item.m_bReadFailed = true;
            }
        }
    } guard{*this, m_saveData, m_bDirty};

    m_bReplayingDeferredOps = true;
    m_bReadFailed           = false;
    m_saveData              = baseline;
    m_bDirty                = dirty;
    ApplyDeferredOpsToRecord(m_saveData, m_deferredOps, this);
    m_deferredOps   = {};
    guard.committed = true;
}

CPlayerStorageItem::PendingMergeOps CPlayerStorageItem::CapturePendingMergeOps() const
{
    PendingMergeOps ops = m_deferredOps;
    ops.path            = m_szStoragePath;
    ops.steamId         = m_saveData.SteamId;
    return ops;
}

bool CPlayerStorageItem::TrySaveData()
{
    if (m_bReplayingDeferredOps)
        return false;
    if (m_bReadFailed && !TryResolvePendingRead())
    {
        return false;
    }

    if (!WriteSaveDataAtomically(m_szStoragePath, m_saveData))
    {
        return false;
    }

    m_bDirty = false;
    if (gpGlobals)
        m_fLastSaveTime = gpGlobals->time;
    return true;
}

void CPlayerStorageItem::SaveData()
{
    if (m_bReadFailed && !TryResolvePendingRead())
    {
        return;
    }
    if (!TrySaveData())
    {
        m_bDirty = true;
    }
}

bool CPlayerStorageItem::TestFlags(STORAGE_FLAGS flag) const
{
    return (m_saveData.Flags & static_cast<unsigned long long>(flag)) != 0;
}

void CPlayerStorageItem::SetFlags(STORAGE_FLAGS flag, bool on)
{
    const auto mask    = static_cast<unsigned long long>(flag);
    const auto updated = on ? (m_saveData.Flags | mask) : (m_saveData.Flags & ~mask);
    if (updated == m_saveData.Flags)
        return;
    m_saveData.Flags = updated;
    MarkDirty();
}

void CPlayerStorageItem::ScoreToCredits(int newScore)
{
    if (m_iScore == newScore)
        return;
    const int limit = GetEccoConfig()->MoneyLimitePerMap;
    if (limit > 0 && m_iLastCredits >= static_cast<std::int64_t>(limit))
        return;

    const double rawDelta = static_cast<double>(static_cast<std::int64_t>(newScore) - static_cast<std::int64_t>(m_iScore)) *
        static_cast<double>(GetEccoConfig()->ScoreToMoneyMultiplier);
    std::int64_t added64 = SafeDoubleToInt64Clamped(rawDelta, INT_MIN, INT_MAX);
    if (limit > 0)
    {
        const std::int64_t remaining = static_cast<std::int64_t>(limit) - m_iLastCredits;
        if (remaining <= 0)
            return;
        if (added64 > remaining)
            added64 = remaining;
    }

    int added = static_cast<int>(std::clamp<std::int64_t>(added64, INT_MIN, INT_MAX));
    Call_OnPlayerScoreToCredits(this, newScore, added);
    AddCredits(added);
    m_iLastCredits = SaturatingAddInt64(m_iLastCredits, static_cast<std::int64_t>(added));
    m_iScore       = newScore;
}

void CPlayerStorageItem::CleanLastCredits()
{
    m_iLastCredits = 0;
    m_iScore       = 0;
}

void CPlayerStorageItem::FlagSelf()
{
    const int saveSet            = GetEccoConfig()->StorePlayerScore;
    bool      deleteOnDisconnect = false;
    bool      deleteOnSeriesEnd  = false;
    if (saveSet < 2)
    {
        if (saveSet <= 0)
        {
            deleteOnDisconnect = true;
        }
        else
        {
            // 系列图保存模式
            // 如果当前是系列图，设置 DELETE_WHEN_SERIES_END 标志
            // 这样如果系列图非正常结束（崩溃、换到其他地图），下次进入时可以检测到并重置金钱
            // 如果系列图正常切换，ServerDeactivate 会保存 g_bIsSeriesMap 状态，下次进入时不会重置
            deleteOnSeriesEnd = true;
        }
    }
    if (m_bReadFailed)
    {
        m_deferredOps.hasFlagOverrides       = true;
        m_deferredOps.flagDeleteOnDisconnect = deleteOnDisconnect;
        m_deferredOps.flagDeleteOnSeriesEnd  = deleteOnSeriesEnd;
        return;
    }
    SetFlags(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT, deleteOnDisconnect);
    SetFlags(STORAGE_FLAGS::DELETE_WHEN_SERIES_END, deleteOnSeriesEnd);
}

const char* CPlayerStorageItem::GetLang()
{
    return m_saveData.Lang;
}

void CPlayerStorageItem::SetLang(const char* lang)
{
    auto& langs = GetAvaliableLangs();
    //strncpy 拷满时不写终止符，必须留一位手动补 0，否则 GetLang 会读越界
    const char* target = (lang != nullptr && std::find(langs.begin(), langs.end(), lang) != langs.end()) ? lang : GetEccoConfig()->DefaultLang.c_str();
    char        nextLang[sizeof(m_saveData.Lang)]{};
    if (target)
    {
        strncpy(nextLang, target, sizeof(nextLang) - 1);
        nextLang[sizeof(nextLang) - 1] = '\0';
    }
    if (m_bReadFailed)
    {
        // 读档尚未恢复时，磁盘真实语言未知；即使与内存临时值相同，也必须记录这次显式赋值。
        memcpy(m_saveData.Lang, nextLang, sizeof(m_saveData.Lang));
        m_deferredOps.hasLangSet = true;
        memcpy(m_deferredOps.lang, nextLang, sizeof(m_deferredOps.lang));
        MarkDirty();
        return;
    }
    if (strncmp(m_saveData.Lang, nextLang, sizeof(m_saveData.Lang)) == 0)
        return;
    memcpy(m_saveData.Lang, nextLang, sizeof(m_saveData.Lang));
    MarkDirty();
}

ADMIN_LEVEL CPlayerStorageItem::GetAdminLevel() const
{
    return ADMIN_LEVEL(m_saveData.Admin);
}

void CPlayerStorageItem::SetAdminLevel(ADMIN_LEVEL level)
{
    short clamped = static_cast<short>(level);
    if (clamped < static_cast<short>(ADMIN_LEVEL::NONE))
        clamped = static_cast<short>(ADMIN_LEVEL::NONE);
    else if (clamped > static_cast<short>(ADMIN_LEVEL::OWNER))
        clamped = static_cast<short>(ADMIN_LEVEL::OWNER);
    if (m_bReadFailed)
    {
        // 读档尚未恢复时，磁盘真实权限可能是 OWNER；撤权设为 NONE 即使与临时值相同也必须记录。
        m_saveData.Admin          = clamped;
        m_deferredOps.hasAdminSet = true;
        m_deferredOps.adminLevel  = clamped;
        MarkDirty();
        return;
    }
    if (m_saveData.Admin == clamped)
        return;
    m_saveData.Admin = clamped;
    MarkDirty();
}

edict_t* CPlayerStorageItem::GetPlayer() const
{
    return m_pPlayer;
}

CPlayerStorageItem::ReadResult CPlayerStorageItem::ReadDataFromPath(const std::string& path, const std::string& fallbackSteamId, save_data_t& outData)
{
    std::error_code statusEc;
    const auto      status = std::filesystem::status(path, statusEc);
    if (statusEc)
    {
        if (statusEc == std::errc::no_such_file_or_directory)
            return ReadResult::NotFound;
        LOG_ERROR(PLID, "Failed to stat player storage '%s': %s", path.c_str(), statusEc.message().c_str());
        return ReadResult::IoError;
    }
    if (!std::filesystem::exists(status))
    {
        return ReadResult::NotFound;
    }
    if (std::filesystem::is_directory(status))
    {
        LOG_ERROR(PLID, "Player storage path '%s' is a directory, cannot read", path.c_str());
        return ReadResult::IoError;
    }

    errno = 0;
    ScopedFileRead file(path);
    if (!file.is_open())
    {
        if (errno == ENOENT)
            return ReadResult::NotFound;
        LOG_ERROR(PLID, "Failed to open player storage '%s' for reading: %s", path.c_str(), std::strerror(errno));
        return ReadResult::IoError;
    }

    save_data_t loaded{};
    file.get().read(reinterpret_cast<char*>(&loaded), sizeof(loaded));
    if (file.get().bad())
    {
        LOG_ERROR(PLID, "I/O error while reading player storage '%s'", path.c_str());
        return ReadResult::IoError;
    }
    if (file.gcount() != static_cast<std::streamsize>(sizeof(loaded)) || file.get().fail())
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': unexpected record size", path.c_str());
        return ReadResult::Corrupted;
    }

    const int nextByte = file.get().peek();
    if (file.get().bad())
    {
        LOG_ERROR(PLID, "I/O error while checking trailing bytes of player storage '%s'", path.c_str());
        return ReadResult::IoError;
    }
    if (nextByte != std::ifstream::traits_type::eof())
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': trailing bytes after record", path.c_str());
        return ReadResult::Corrupted;
    }

    if (!HasNullTerminator(loaded.SteamId, sizeof(loaded.SteamId)) ||
        !HasNullTerminator(loaded.Lang, sizeof(loaded.Lang)))
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': unterminated string field", path.c_str());
        return ReadResult::Corrupted;
    }

    if (loaded.Admin < static_cast<short>(ADMIN_LEVEL::NONE) ||
        loaded.Admin > static_cast<short>(ADMIN_LEVEL::OWNER))
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': admin level %d out of range", path.c_str(), loaded.Admin);
        return ReadResult::Corrupted;
    }

    if ((loaded.Flags & ~kKnownStorageFlagsMask) != 0)
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': invalid storage flags 0x%llx", path.c_str(), loaded.Flags);
        return ReadResult::Corrupted;
    }

    if (loaded.SteamId[0] == '\0')
    {
        strncpy(loaded.SteamId, fallbackSteamId.c_str(), sizeof(loaded.SteamId) - 1);
        loaded.SteamId[sizeof(loaded.SteamId) - 1] = '\0';
    }

    loaded.Credits = ClampCredits(loaded.Credits);
    outData        = loaded;
    return ReadResult::Ok;
}

CPlayerStorageItem::ReadResult CPlayerStorageItem::ReadData()
{
    return ReadDataFromPath(m_szStoragePath, m_saveData.SteamId, m_saveData);
}

void CPlayerStorageItem::FlushData()
{
    if (m_bReadFailed)
    {
        if (!TryResolvePendingRead())
            return;
    }
    if (!m_bDirty)
        return;
    TrySaveData();
}

void CPlayerStorageItem::MarkDirty()
{
    m_bDirty        = true;
    float saveDelay = GetEccoConfig()->SaveDelayTime;
    if (saveDelay < 0)
    {
        FlushData();
    }
}
