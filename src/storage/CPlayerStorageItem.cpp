#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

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

bool HasNullTerminator(const char* buffer, size_t size)
{
    return std::memchr(buffer, '\0', size) != nullptr;
}
} // namespace

int CPlayerStorageItem::ClampCredits(std::int64_t credits)
{
    return static_cast<int>(std::clamp<std::int64_t>(credits, kMinCredits, kMaxCredits));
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

CPlayerStorageItem::CPlayerStorageItem(edict_t* pent) : m_iScore(0), m_pPlayer(pent)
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
    m_szStoragePath       = storagePath.string();
    const bool fileExists = std::filesystem::exists(m_szStoragePath);
    if (fileExists && ReadData())
    {
        extern bool g_bIsSeriesMap;
        // 检查是否应该重置分数
        // 如果有 DELETE_WHEN_SERIES_END 标志但当前不是系列图，说明系列图已结束，应该重置
        const bool shouldResetScore =
            (TestFlags(STORAGE_FLAGS::DELETE_WHEN_SERIES_END) && !g_bIsSeriesMap) ||
            (TestFlags(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT));
        if (shouldResetScore)
        {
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
        FlagSelf();
        // 更新后的标志需要保存
        SaveData();
    }
    else
    {
        if (fileExists)
        {
            ResetToDefaultState(steamId, startScore);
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

void CPlayerStorageItem::SetCredits(int ulCredits)
{
    int targetCredits = ClampCredits(ulCredits);
    Call_OnPlayerCreditsChanged(this, m_saveData.Credits, targetCredits);
    m_saveData.Credits = ClampCredits(targetCredits);
    MarkDirty();
}

void CPlayerStorageItem::AddCredits(int ulCredits)
{
    const std::int64_t sum = static_cast<std::int64_t>(m_saveData.Credits) + static_cast<std::int64_t>(ulCredits);
    SetCredits(ClampCredits(sum));
}

bool CPlayerStorageItem::TrySaveData()
{
    if (m_szStoragePath.empty())
    {
        LOG_ERROR(PLID, "Failed to save player storage: storage path is empty");
        return false;
    }

    errno = 0;
    ScopedFileWrite file(m_szStoragePath, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        LOG_ERROR(PLID, "Failed to open player storage '%s' for writing: %s", m_szStoragePath.c_str(), std::strerror(errno));
        return false;
    }

    file.get().write(reinterpret_cast<const char*>(&m_saveData), sizeof(m_saveData));
    file.get().flush();
    const bool writeOk = file.good();
    file.get().close();
    const bool closeOk = !file.get().fail() && !file.get().bad();
    if (!writeOk || !closeOk)
    {
        LOG_ERROR(PLID, "Failed to write player storage '%s': %s", m_szStoragePath.c_str(), std::strerror(errno));
        return false;
    }

    m_bDirty = false;
    if (gpGlobals)
        m_fLastSaveTime = gpGlobals->time;
    return true;
}

void CPlayerStorageItem::SaveData()
{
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
    int limit = GetEccoConfig()->MoneyLimitePerMap;
    if (limit > 0 && m_iLastCredits >= limit)
        return;
    const double delta = static_cast<double>(static_cast<std::int64_t>(newScore) - static_cast<std::int64_t>(m_iScore)) *
        static_cast<double>(GetEccoConfig()->ScoreToMoneyMultiplier);
    int added = ClampCredits(static_cast<std::int64_t>(delta));
    if (limit > 0 && static_cast<std::int64_t>(m_iLastCredits) + added > limit)
        added = limit - m_iLastCredits;
    Call_OnPlayerScoreToCredits(this, newScore, added);
    AddCredits(added);
    m_iLastCredits = ClampCredits(static_cast<std::int64_t>(m_iLastCredits) + added);
    m_iScore       = newScore;
}

void CPlayerStorageItem::CleanLastCredits()
{
    m_iLastCredits = 0;
    m_iScore       = 0;
}

void CPlayerStorageItem::FlagSelf()
{
    extern bool g_bIsSeriesMap;
    const int   saveSet            = GetEccoConfig()->StorePlayerScore;
    bool        deleteOnDisconnect = false;
    bool        deleteOnSeriesEnd  = false;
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
    MarkDirty();
}

edict_t* CPlayerStorageItem::GetPlayer() const
{
    return m_pPlayer;
}

bool CPlayerStorageItem::ReadData()
{
    ScopedFileRead file(m_szStoragePath);
    if (!file.is_open())
    {
        LOG_ERROR(PLID, "Failed to open player storage '%s' for reading", m_szStoragePath.c_str());
        return false;
    }

    save_data_t loaded{};
    file.get().read(reinterpret_cast<char*>(&loaded), sizeof(loaded));
    if (file.gcount() != static_cast<std::streamsize>(sizeof(loaded)) || file.get().fail() ||
        file.get().peek() != std::ifstream::traits_type::eof())
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': unexpected record size", m_szStoragePath.c_str());
        return false;
    }

    if (!HasNullTerminator(loaded.SteamId, sizeof(loaded.SteamId)) ||
        !HasNullTerminator(loaded.Lang, sizeof(loaded.Lang)))
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': unterminated string field", m_szStoragePath.c_str());
        return false;
    }

    if (loaded.Admin < static_cast<short>(ADMIN_LEVEL::NONE) ||
        loaded.Admin > static_cast<short>(ADMIN_LEVEL::OWNER))
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': admin level %d out of range", m_szStoragePath.c_str(), loaded.Admin);
        return false;
    }

    if ((loaded.Flags & ~kKnownStorageFlagsMask) != 0)
    {
        LOG_ERROR(PLID, "Corrupted player storage '%s': invalid storage flags 0x%llx", m_szStoragePath.c_str(), loaded.Flags);
        return false;
    }

    if (loaded.SteamId[0] == '\0')
    {
        strncpy(loaded.SteamId, m_saveData.SteamId, sizeof(loaded.SteamId) - 1);
        loaded.SteamId[sizeof(loaded.SteamId) - 1] = '\0';
    }

    loaded.Credits = ClampCredits(loaded.Credits);
    m_saveData     = loaded;
    return true;
}

void CPlayerStorageItem::FlushData()
{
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