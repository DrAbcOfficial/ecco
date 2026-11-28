#pragma once
#include <cstdint>
#include <string>
#include "api/IPlayerStorageItem.h"

class CPlayerStorageItem : public IPlayerStorageItem
{
public:
    static constexpr int kMinCredits = -100000000;
    static constexpr int kMaxCredits = 100000000;
    static int           ClampCredits(std::int64_t credits);

    CPlayerStorageItem(edict_t* pent);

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

    void FlagSelf();
    void FlushData();
    bool IsDirty() const { return m_bDirty; }

private:
    std::string m_szStoragePath{};

    struct save_data_t
    {
        char               SteamId[24];
        int                Credits;
        char               Lang[16];
        short              Admin;
        unsigned long long Flags;
    };
    save_data_t m_saveData{};

public:
    edict_t* m_pPlayer      = nullptr;
    int      m_iScore       = 0;
    int      m_iLastCredits = 0;

private:
    void ResetToDefaultState(const std::string& steamId, int startScore);
    bool ReadData();
    bool TrySaveData();
    void MarkDirty();

private:
    inline static std::uint64_t s_lastScriptGeneration = 0;
    const std::uint64_t         m_scriptGeneration     = ++s_lastScriptGeneration;

    bool  m_bDirty        = false;
    float m_fLastSaveTime = 0;
};
