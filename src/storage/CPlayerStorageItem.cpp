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

void CPlayerStorageItem::ResetToDefaultState(const std::string& steamId, int startScore)
{
    m_saveData = save_data_t{};
    strncpy(m_saveData.SteamId, steamId.c_str(), sizeof(m_saveData.SteamId) - 1);
    m_saveData.SteamId[sizeof(m_saveData.SteamId) - 1] = '\0';
    m_saveData.Credits                                 = ClampCredits(startScore);
    m_saveData.Admin                                   = static_cast<short>(ADMIN_LEVEL::NONE);
    m_saveData.Flags                                   = static_cast<unsigned long long>(STORAGE_FLAGS::NONE);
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

CPlayerStorageItem::CPlayerStorageItem(edict_t* pent, const PendingSaveSnapshot* pendingSnapshot) : m_iScore(0), m_pPlayer(pent)
{
    if (!pent)
        return;
    const std::string steamId    = GetPlayerSteamId(pent);
    const int         startScore = ClampCredits(GetEccoConfig()->PlayerStartScore);
    ResetToDefaultState(steamId, startScore);

    std::filesystem::path storagePath(GetGameDir());
    storagePath /= "addons/ecco/";
    storagePath /= GetEccoConfig()->Path.Data;
    if (!std::filesystem::exists(storagePath))
    {
        std::error_code ec;
        std::filesystem::create_directories(storagePath, ec);
    }
    storagePath /= m_saveData.SteamId;
    m_szStoragePath = storagePath.string();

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
        ApplyPostLoadResetIfNeeded(startScore);
        FlagSelf();
        // 更新后的标志需要保存
        SaveData();
    }
    else if (readResult == ReadResult::IoError)
    {
        // 读取发生 I/O 失败时保留原文件，阻止用默认状态覆盖磁盘上的有效存档，待恢复可读后重试。
        ResetToDefaultState(steamId, startScore);
        m_bReadFailed = true;
        m_bDirty      = false;
    }
    else
    {
        // 文件不存在或内容校验损坏：使用默认新玩家状态并落盘。
        ResetToDefaultState(steamId, startScore);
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

void CPlayerStorageItem::ApplyCredits(int targetCredits, bool isAbsoluteSet, std::int64_t delta)
{
    int clampedTarget = ClampCredits(targetCredits);
    Call_OnPlayerCreditsChanged(this, m_saveData.Credits, clampedTarget);
    const int finalCredits = ClampCredits(clampedTarget);
    if (m_bReadFailed)
    {
        if (isAbsoluteSet)
        {
            m_bDeferredCreditsSet   = true;
            m_iDeferredCreditsDelta = 0;
        }
        else if (!m_bDeferredCreditsSet)
        {
            const std::int64_t effectiveDelta = static_cast<std::int64_t>(finalCredits) - static_cast<std::int64_t>(m_saveData.Credits);
            m_iDeferredCreditsDelta           = SaturatingAddInt64(m_iDeferredCreditsDelta, (clampedTarget == ClampCredits(targetCredits)) ? delta : effectiveDelta);
        }
    }
    m_saveData.Credits = finalCredits;
    MarkDirty();
}

void CPlayerStorageItem::SetCredits(int ulCredits)
{
    ApplyCredits(ulCredits, true, 0);
}

void CPlayerStorageItem::AddCredits(int ulCredits)
{
    const std::int64_t sum = static_cast<std::int64_t>(m_saveData.Credits) + static_cast<std::int64_t>(ulCredits);
    ApplyCredits(ClampCredits(sum), false, static_cast<std::int64_t>(ulCredits));
}

bool CPlayerStorageItem::TryResolvePendingRead()
{
    if (!m_bReadFailed)
        return true;

    const save_data_t localChanges = m_saveData;
    const ReadResult  readResult   = ReadData();
    if (readResult == ReadResult::IoError)
    {
        m_saveData = localChanges;
        return false;
    }

    const int startScore = ClampCredits(GetEccoConfig()->PlayerStartScore);
    if (readResult == ReadResult::Ok)
    {
        const bool         deferredCreditsSet   = m_bDeferredCreditsSet;
        const std::int64_t deferredCreditsDelta = m_iDeferredCreditsDelta;
        const bool         deferredLangSet      = m_bDeferredLangSet;
        const bool         deferredAdminSet     = m_bDeferredAdminSet;

        m_bReadFailed           = false;
        m_bDeferredCreditsSet   = false;
        m_iDeferredCreditsDelta = 0;
        m_bDeferredLangSet      = false;
        m_bDeferredAdminSet     = false;
        m_bDirty                = false;

        ApplyPostLoadResetIfNeeded(startScore);
        if (deferredCreditsSet)
        {
            m_saveData.Credits = ClampCredits(localChanges.Credits);
            m_bDirty           = true;
        }
        else if (deferredCreditsDelta != 0)
        {
            m_saveData.Credits = ClampCredits(static_cast<std::int64_t>(m_saveData.Credits) + deferredCreditsDelta);
            m_bDirty           = true;
        }
        if (deferredLangSet)
        {
            memcpy(m_saveData.Lang, localChanges.Lang, sizeof(m_saveData.Lang));
            m_bDirty = true;
        }
        if (deferredAdminSet)
        {
            m_saveData.Admin = localChanges.Admin;
            m_bDirty         = true;
        }
        FlagSelf();
        return true;
    }

    // 文件在重试时确认不存在或已损坏：保留当前内存状态并解除读错误阻塞。
    m_saveData              = localChanges;
    m_bReadFailed           = false;
    m_bDeferredCreditsSet   = false;
    m_iDeferredCreditsDelta = 0;
    m_bDeferredLangSet      = false;
    m_bDeferredAdminSet     = false;
    m_bDirty                = true;
    FlagSelf();
    return true;
}

bool CPlayerStorageItem::TrySaveData()
{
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
    if (m_bReadFailed)
        return;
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
    if (strncmp(m_saveData.Lang, nextLang, sizeof(m_saveData.Lang)) == 0)
        return;
    memcpy(m_saveData.Lang, nextLang, sizeof(m_saveData.Lang));
    if (m_bReadFailed)
        m_bDeferredLangSet = true;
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
    if (m_saveData.Admin == clamped)
        return;
    m_saveData.Admin = clamped;
    if (m_bReadFailed)
        m_bDeferredAdminSet = true;
    MarkDirty();
}

edict_t* CPlayerStorageItem::GetPlayer() const
{
    return m_pPlayer;
}

CPlayerStorageItem::ReadResult CPlayerStorageItem::ReadData()
{
    std::error_code statusEc;
    const auto      status = std::filesystem::status(m_szStoragePath, statusEc);
    if (statusEc)
    {
        if (statusEc == std::errc::no_such_file_or_directory)
            return ReadResult::NotFound;
        LOG_ERROR(PLID, "Failed to stat player storage '%s': %s", m_szStoragePath.c_str(), statusEc.message().c_str());
        return ReadResult::IoError;
    }
    if (!std::filesystem::exists(status))
    {
        return ReadResult::NotFound;
    }
    if (std::filesystem::is_directory(status))
    {
        LOG_ERROR(PLID, "Player storage path '%s' is a directory, cannot read", m_szStoragePath.c_str());
        return ReadResult::IoError;
    }

    errno = 0;
    ScopedFileRead file(m_szStoragePath);
    if (!file.is_open())
    {
        if (errno == ENOENT)
            return ReadResult::NotFound;
        LOG_ERROR(PLID, "Failed to open player storage '%s' for reading: %s", m_szStoragePath.c_str(), std::strerror(errno));
        return ReadResult::IoError;
    }

    save_data_t loaded{};
    file.get().read(reinterpret_cast<char*>(&loaded), sizeof(loaded));
    if (file.get().bad())
    {
        LOG_ERROR(PLID, "I/O error while reading player storage '%s'", m_szStoragePath.c_str());
        return ReadResult::IoError;
    }
    if (file.gcount() != static_cast<std::streamsize>(sizeof(loaded)) || file.get().fail())
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': unexpected record size", m_szStoragePath.c_str());
        return ReadResult::Corrupted;
    }

    const int nextByte = file.get().peek();
    if (file.get().bad())
    {
        LOG_ERROR(PLID, "I/O error while checking trailing bytes of player storage '%s'", m_szStoragePath.c_str());
        return ReadResult::IoError;
    }
    if (nextByte != std::ifstream::traits_type::eof())
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': trailing bytes after record", m_szStoragePath.c_str());
        return ReadResult::Corrupted;
    }

    if (!HasNullTerminator(loaded.SteamId, sizeof(loaded.SteamId)) ||
        !HasNullTerminator(loaded.Lang, sizeof(loaded.Lang)))
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': unterminated string field", m_szStoragePath.c_str());
        return ReadResult::Corrupted;
    }

    if (loaded.Admin < static_cast<short>(ADMIN_LEVEL::NONE) ||
        loaded.Admin > static_cast<short>(ADMIN_LEVEL::OWNER))
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': admin level %d out of range", m_szStoragePath.c_str(), loaded.Admin);
        return ReadResult::Corrupted;
    }

    if ((loaded.Flags & ~kKnownStorageFlagsMask) != 0)
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': invalid storage flags 0x%llx", m_szStoragePath.c_str(), loaded.Flags);
        return ReadResult::Corrupted;
    }

    if (loaded.SteamId[0] == '\0')
    {
        strncpy(loaded.SteamId, m_saveData.SteamId, sizeof(loaded.SteamId) - 1);
        loaded.SteamId[sizeof(loaded.SteamId) - 1] = '\0';
    }

    loaded.Credits = ClampCredits(loaded.Credits);
    m_saveData     = loaded;
    return ReadResult::Ok;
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