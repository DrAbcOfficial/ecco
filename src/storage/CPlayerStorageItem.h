#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "api/IPlayerStorageItem.h"

class CPlayerStorageItem : public IPlayerStorageItem
{
public:
    static constexpr int kMinCredits = -100000000;
    static constexpr int kMaxCredits = 100000000;
    static int           ClampCredits(std::int64_t credits);

    struct save_data_t
    {
        char               SteamId[24];
        int                Credits;
        char               Lang[16];
        short              Admin;
        unsigned long long Flags;
    };

    struct PendingSaveSnapshot
    {
        std::string path;
        save_data_t data{};
    };

    // 用分段线性钳制函数 F(x) = clamp(x + shift, lo, hi) 精确等价表示任意序列的逐笔 SetCredits/AddCredits 组合，
    // 确保读档恢复前触及 [-1e8, +1e8] 边界的多笔往返交易按逐笔钳制语义合并，且保持 O(1) 空间。
    struct CreditTransform
    {
        int          lo       = kMinCredits;
        int          hi       = kMaxCredits;
        std::int64_t shift    = 0;
        bool         modified = false;

        bool HasChanges() const { return modified; }
        void Reset();
        void ComposeSet(int value);
        void ComposeAdd(std::int64_t delta);
        void Compose(const CreditTransform& next);
        int  Apply(int baseCredits) const;
    };

    struct PendingMergeOps
    {
        struct HookedCreditChange
        {
            CreditTransform preceding;
            bool            absolute;
            int             amount;
        };
        std::vector<HookedCreditChange> hookedChanges;
        std::string                     path;
        std::string                     steamId;
        int                             startScore       = 0;
        bool                            entryIsSeriesMap = false;
        CreditTransform                 credits{};
        bool                            hasLangSet = false;
        char                            lang[16]{};
        bool                            hasAdminSet            = false;
        short                           adminLevel             = 0;
        bool                            hasFlagOverrides       = false;
        bool                            flagDeleteOnDisconnect = false;
        bool                            flagDeleteOnSeriesEnd  = false;

        bool HasAnyChange() const { return !hookedChanges.empty() || credits.HasChanges() || hasLangSet || hasAdminSet || hasFlagOverrides; }
        void Compose(const PendingMergeOps& next);
    };

    enum class MergeFlushResult
    {
        Saved,
        MergedWriteFailed,
        RetryReadLater
    };

    static std::string      BuildStoragePath(const std::string& steamId);
    static bool             WriteSaveDataAtomically(const std::string& path, const save_data_t& data);
    static MergeFlushResult TryMergeAndSaveAtomically(const PendingMergeOps& pending, PendingSaveSnapshot* outFallbackSnapshot);

    explicit CPlayerStorageItem(edict_t* pent) : m_pPlayer(pent) {}
    void Load(const PendingSaveSnapshot* pendingSnapshot = nullptr, const PendingMergeOps* pendingMerge = nullptr);

    virtual int         GetCredits() const;
    virtual const char* GetSteamId() const;
    virtual const char* GetName() const;

    virtual void SetCredits(int ulCredits);
    virtual void AddCredits(int ulCredits);

    virtual const char* GetLang();
    virtual void        SetLang(const char* lang);

    virtual ADMIN_LEVEL GetAdminLevel() const;
    virtual void        SetAdminLevel(ADMIN_LEVEL level);

    virtual edict_t* GetPlayer() const;
    std::uint64_t    GetScriptGeneration() const { return m_scriptGeneration; }

    virtual void SaveData();

    virtual bool TestFlags(STORAGE_FLAGS flag) const;
    virtual void SetFlags(STORAGE_FLAGS flag, bool on);

    void ScoreToCredits(int newScore);
    void CleanLastCredits();

    void                FlagSelf();
    void                FlushData();
    bool                IsDirty() const { return m_bDirty; }
    bool                HasPendingReadError() const { return m_bReadFailed; }
    bool                HasPendingMergeChanges() const { return m_bReadFailed && m_deferredOps.HasAnyChange(); }
    const std::string&  GetStoragePath() const { return m_szStoragePath; }
    PendingSaveSnapshot CaptureSaveSnapshot() const { return PendingSaveSnapshot{m_szStoragePath, m_saveData}; }
    PendingMergeOps     CapturePendingMergeOps() const;

private:
    enum class ReadResult
    {
        Ok,
        NotFound,
        Corrupted,
        IoError
    };

    std::string m_szStoragePath{};
    save_data_t m_saveData{};

public:
    edict_t*     m_pPlayer      = nullptr;
    int          m_iScore       = 0;
    std::int64_t m_iLastCredits = 0;

private:
    static ReadResult  ReadDataFromPath(const std::string& path, const std::string& fallbackSteamId, save_data_t& outData);
    static void        ApplyDeferredOpsToRecord(save_data_t& record, const PendingMergeOps& ops, CPlayerStorageItem* player = nullptr);
    static save_data_t DefaultSaveData(const std::string& steamId, int startScore);
    void               ApplyPostLoadResetIfNeeded(int startScore);
    void               ApplyCredits(int amount, bool isAbsoluteSet);
    ReadResult         ReadData();
    void               ReplayDeferredOps(const save_data_t& baseline, bool dirty);
    bool               TryResolvePendingRead();
    bool               TrySaveData();
    void               MarkDirty();

private:
    inline static std::uint64_t s_lastScriptGeneration = 0;
    const std::uint64_t         m_scriptGeneration     = ++s_lastScriptGeneration;

    bool            m_bDirty                = false;
    bool            m_bReadFailed           = false;
    bool            m_bReplayingDeferredOps = false;
    PendingMergeOps m_deferredOps{};
    float           m_fLastSaveTime = 0;
};
