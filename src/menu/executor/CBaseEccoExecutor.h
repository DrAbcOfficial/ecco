#pragma once
#include "api/IEccoBaseExcutor.h"
#include <cstdint>
#include <string>

class CBaseEccoExecutor : public IEccoBaseExcutor
{
public:
    virtual void        Excute(edict_t* pPlayer, int selection);
    virtual std::string GetDisplayName(edict_t* pPlyaer);
    virtual size_t      GetIndex();
    virtual const char* GetDisplayNameRaw(edict_t* pPlyaer);
    virtual const char* GetId();
    virtual int         GetCost() const;
    std::uint64_t       GetScriptGeneration() const { return m_scriptGeneration; }

public:
    size_t      m_iIndex = 0;
    std::string m_szDisplayNameCache{};
    std::string m_szId{};

private:
    inline static std::uint64_t s_lastScriptGeneration = 0;
    const std::uint64_t         m_scriptGeneration     = ++s_lastScriptGeneration;
};
