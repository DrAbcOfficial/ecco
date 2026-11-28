#include "entity_op_bridge.h"
#include "legacy_sven_entity.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{

void Check(bool condition, const char* message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

struct MockSvenHost final : public goldsrcext::svencoop::ISvenCoopEntityOpExt
{
    int      precacheCalls    = 0;
    int      traceAttackCalls = 0;
    int      takeDamageCalls  = 0;
    int      takeHealthCalls  = 0;
    int      takeArmorCalls   = 0;
    int      beginReviveCalls = 0;
    float    lastDamage       = 0.0f;
    float    lastDir[3]       = {0.0f, 0.0f, 0.0f};
    float    lastHealth       = 0.0f;
    int      lastHealthCap    = -1;
    float    lastArmor        = 0.0f;
    int      lastArmorCap     = -1;
    float    lastRevive       = 0.0f;
    edict_s* expectedEdict    = nullptr;
    bool     playerFlag       = true;

    edict_s* PrivateDataToEdict(const void* privateData) const noexcept override
    {
        return privateData ? expectedEdict : nullptr;
    }

    bool IsPlayer(const edict_s* entity) const noexcept override
    {
        return entity == expectedEdict && playerFlag;
    }

    bool IsAlive(const edict_s* entity) const noexcept override
    {
        return entity == expectedEdict;
    }

    void Precache(edict_s* entity) noexcept override
    {
        if (entity == expectedEdict)
            ++precacheCalls;
    }

    void TraceAttack(edict_s* entity, entvars_s*, float damage, const float* direction, void*, int) noexcept override
    {
        if (entity == expectedEdict)
        {
            ++traceAttackCalls;
            lastDamage = damage;
            if (direction)
            {
                lastDir[0] = direction[0];
                lastDir[1] = direction[1];
                lastDir[2] = direction[2];
            }
        }
    }

    int TakeDamage(edict_s* entity, entvars_s*, entvars_s*, float damage, int bitsDamageType) noexcept override
    {
        if (entity == expectedEdict)
        {
            ++takeDamageCalls;
            lastDamage = damage;
            return bitsDamageType + 7;
        }
        return 0;
    }

    bool TakeHealth(edict_s* entity, float health, int) noexcept override
    {
        if (entity == expectedEdict)
        {
            ++takeHealthCalls;
            lastHealth    = health;
            lastHealthCap = -99;
            return true;
        }
        return false;
    }

    void Killed(edict_s*, entvars_s*, int) noexcept override {}

    edict_s* Respawn(edict_s*) noexcept override { return nullptr; }

    void Use(edict_s*, edict_s*, edict_s*, int, float) noexcept override {}

    bool TakeHealthCap(edict_s* entity, float health, int, int healthCap) noexcept override
    {
        if (entity == expectedEdict)
        {
            ++takeHealthCalls;
            lastHealth    = health;
            lastHealthCap = healthCap;
            return true;
        }
        return false;
    }

    bool TakeArmor(edict_s* entity, float armor, int, int armorCap) noexcept override
    {
        if (entity == expectedEdict)
        {
            ++takeArmorCalls;
            lastArmor    = armor;
            lastArmorCap = armorCap;
            return true;
        }
        return false;
    }

    bool IsRevivable(const edict_s*) const noexcept override { return true; }

    void BeginRevive(edict_s* entity, float timeUntilRevive) noexcept override
    {
        if (entity == expectedEdict)
        {
            ++beginReviveCalls;
            lastRevive = timeUntilRevive;
        }
    }

    void EndRevive(edict_s*, float) noexcept override {}

    bool        IsMonster(const edict_s*) const noexcept override { return false; }
    int         Classify(const edict_s*) const noexcept override { return 0; }
    bool        BodyTarget(const edict_s*, const float[3], float[3]) const noexcept override { return false; }
    int         IRelationship(const edict_s*, const edict_s*, bool) const noexcept override { return 0; }
    bool        FVisible(const edict_s*, const edict_s*, bool) const noexcept override { return false; }
    bool        IsFacing(const edict_s*, const entvars_s*, float) const noexcept override { return false; }
    int         GiveAmmo(edict_s*, int, const char*, int, bool) noexcept override { return -1; }
    const char* GetMonsterFormattedName(const edict_s*) const noexcept override { return ""; }
    edict_s*    GetMonsterEnemy(const edict_s*) const noexcept override { return nullptr; }
    void        SetMonsterEnemy(edict_s*, edict_s*) noexcept override {}
    float       GetMonsterFieldOfView(const edict_s*) const noexcept override { return 0.0f; }
    void        SetMonsterFieldOfView(edict_s*, float) noexcept override {}
    float       GetMonsterDistTooFar(const edict_s*) const noexcept override { return 0.0f; }
    void        SetMonsterDistTooFar(edict_s*, float) noexcept override {}
    float       GetMonsterDistLook(const edict_s*) const noexcept override { return 0.0f; }
    void        SetMonsterDistLook(edict_s*, float) noexcept override {}
};

MockSvenHost* g_activeSvenHost = nullptr;
bool          g_exposeBaseOnly = false;

IBaseInterface* MockCreateInterface(const char* name, int* returnCode)
{
    if (!g_activeSvenHost || !name)
    {
        if (returnCode)
            *returnCode = IFACE_FAILED;
        return nullptr;
    }
    if (!g_exposeBaseOnly && 0 == std::strcmp(name, goldsrcext::svencoop::kSvenCoopEntityOpExtInterfaceName))
    {
        if (returnCode)
            *returnCode = IFACE_OK;
        return g_activeSvenHost;
    }
    if (0 == std::strcmp(name, goldsrcext::kGoldSrcEntityOpExtInterfaceName))
    {
        if (returnCode)
            *returnCode = IFACE_OK;
        return static_cast<goldsrcext::IGoldSrcEntityOpExt*>(g_activeSvenHost);
    }
    if (returnCode)
        *returnCode = IFACE_FAILED;
    return nullptr;
}

// Polymorphic fake entity verifying real C++ virtual dispatch calling conventions
// (__thiscall on Win32, cdecl on Linux i386) via gamedata vfunc slot indices.
class FakeLegacyEntity
{
public:
    entvars_t* pev = nullptr;

    int        precacheCalls    = 0;
    int        traceAttackCalls = 0;
    int        takeDamageCalls  = 0;
    int        takeHealthCalls  = 0;
    int        takeArmorCalls   = 0;
    int        beginReviveCalls = 0;
    entvars_t* lastAttacker     = nullptr;
    float      lastDamage       = 0.0f;
    Vector     lastDir          = Vector(0, 0, 0);
    int        lastDamageType   = 0;
    float      lastHealth       = 0.0f;
    int        lastHealthCap    = -1;
    float      lastArmor        = 0.0f;
    int        lastArmorCap     = -1;
    float      lastRevive       = 0.0f;
    bool       playerFlag       = true;

    // Slot 0
    virtual void Precache()
    {
        ++precacheCalls;
    }

    // Slot 1
    virtual void TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult*, int bitsDamageType)
    {
        ++traceAttackCalls;
        lastAttacker   = pevAttacker;
        lastDamage     = flDamage;
        lastDir        = vecDir;
        lastDamageType = bitsDamageType;
    }

    // Slot 2
    virtual int TakeDamage(entvars_t*, entvars_t* pevAttacker, float flDamage, int bitsDamageType)
    {
        ++takeDamageCalls;
        lastAttacker   = pevAttacker;
        lastDamage     = flDamage;
        lastDamageType = bitsDamageType;
        return 42;
    }

    // Slot 3
    virtual bool TakeHealth(float flHealth, int bitsDamageType, int healthCap)
    {
        ++takeHealthCalls;
        lastHealth     = flHealth;
        lastDamageType = bitsDamageType;
        lastHealthCap  = healthCap;
        return true;
    }

    // Slot 4
    virtual bool TakeArmor(float flArmor, int bitsDamageType, int armorCap)
    {
        ++takeArmorCalls;
        lastArmor      = flArmor;
        lastDamageType = bitsDamageType;
        lastArmorCap   = armorCap;
        return true;
    }

    // Slot 5
    virtual bool IsPlayer()
    {
        return playerFlag;
    }

    // Slot 6
    virtual void BeginRevive(float flTimeUntilRevive)
    {
        ++beginReviveCalls;
        lastRevive = flTimeUntilRevive;
    }
};

meta_gamesymbol_status_t MockResolveVFuncIndex(void* moduleBase, const char* symbolName, uint32_t* outIndex)
{
    if (!moduleBase || !symbolName || !outIndex)
        return META_GAMESYMBOL_INVALID_ARGUMENT;

    if (0 == std::strcmp(symbolName, "CBaseEntity_Precache"))
        *outIndex = 0;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TraceAttack"))
        *outIndex = 1;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TakeDamage"))
        *outIndex = 2;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TakeHealth"))
        *outIndex = 3;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TakeArmor"))
        *outIndex = 4;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_IsPlayer"))
        *outIndex = 5;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_BeginRevive"))
        *outIndex = 6;
    else
        return META_GAMESYMBOL_SYMBOL_NOT_FOUND;

    return META_GAMESYMBOL_OK;
}

void TestHostSvenCoop()
{
    MockSvenHost host;
    edict_t      ent{};
    ent.pvPrivateData  = &host;
    host.expectedEdict = &ent;
    g_activeSvenHost   = &host;
    g_exposeBaseOnly   = false;

    EccoEntityOp::EntityOpBridge bridge;
    bridge.AcquireWithFactory(&MockCreateInterface, nullptr, nullptr);
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::HostSvenCoop, "selects HostSvenCoop when ISvenCoopEntityOpExt is exported");
    Check(bridge.PrivateDataToEdict(ent.pvPrivateData) == &ent, "HostSvenCoop PrivateDataToEdict");

    bool isPlayer = false;
    Check(bridge.IsPlayer(&ent, &isPlayer) && isPlayer, "HostSvenCoop IsPlayer");
    Check(bridge.Precache(&ent) && host.precacheCalls == 1, "HostSvenCoop Precache");

    TraceResult tr{};
    Check(bridge.TraceAttack(&ent, &ent.v, 15.5f, Vector(1.0f, 2.0f, 3.0f), &tr, EccoEntityOp::kDmgGeneric), "HostSvenCoop TraceAttack");
    Check(host.traceAttackCalls == 1 && std::fabs(host.lastDamage - 15.5f) < 0.001f && std::fabs(host.lastDir[2] - 3.0f) < 0.001f, "HostSvenCoop TraceAttack forwarded args");

    int dmgResult = 0;
    Check(bridge.TakeDamage(&ent, nullptr, &ent.v, 25.0f, 10, &dmgResult) && dmgResult == 17, "HostSvenCoop TakeDamage");

    bool healthResult = false;
    Check(bridge.TakeHealth(&ent, 30.0f, EccoEntityOp::kDmgMedkitHeal, 200, &healthResult) && healthResult && host.lastHealthCap == 200, "HostSvenCoop TakeHealthCap");

    bool armorResult = false;
    Check(bridge.TakeArmor(&ent, 40.0f, EccoEntityOp::kDmgMedkitHeal, 150, &armorResult) && armorResult && host.lastArmorCap == 150, "HostSvenCoop TakeArmor");

    Check(bridge.BeginRevive(&ent, 2.5f) && host.beginReviveCalls == 1 && std::fabs(host.lastRevive - 2.5f) < 0.001f, "HostSvenCoop BeginRevive");
}

void TestHostGoldSrcWithSvenFallback()
{
    MockSvenHost     host;
    FakeLegacyEntity legacy;
    edict_t          ent{};
    ent.v.pContainingEntity = &ent;
    legacy.pev              = &ent.v;
    ent.pvPrivateData       = &legacy;
    host.expectedEdict      = &ent;
    g_activeSvenHost        = &host;
    g_exposeBaseOnly        = true;

    mutil_funcs_t util{};
    util.pfnResolveGameVFuncIndex = &MockResolveVFuncIndex;
    int fakeModuleBase            = 1;

    EccoEntityOp::EntityOpBridge bridge;
    bridge.AcquireWithFactory(&MockCreateInterface, &fakeModuleBase, &util);
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::HostGoldSrc, "selects HostGoldSrc when only base interface is exported");

    bool healthResult = false;
    Check(bridge.TakeHealth(&ent, 12.0f, EccoEntityOp::kDmgMedkitHeal, 0, &healthResult) && healthResult && host.lastHealthCap == -99, "HostGoldSrc uses base TakeHealth");

    bool armorResult = false;
    Check(bridge.TakeArmor(&ent, 18.0f, EccoEntityOp::kDmgMedkitHeal, 100, &armorResult) && armorResult && legacy.takeArmorCalls == 1 && legacy.lastArmorCap == 100, "HostGoldSrc falls back to gamedata for TakeArmor");

    Check(bridge.BeginRevive(&ent, 1.25f) && legacy.beginReviveCalls == 1 && std::fabs(legacy.lastRevive - 1.25f) < 0.001f, "HostGoldSrc falls back to gamedata for BeginRevive");
}

void TestLegacyGamedataFallback()
{
    FakeLegacyEntity legacy;
    edict_t          ent{};
    ent.v.pContainingEntity = &ent;
    legacy.pev              = &ent.v;
    ent.pvPrivateData       = &legacy;

    mutil_funcs_t util{};
    util.pfnResolveGameVFuncIndex = &MockResolveVFuncIndex;
    int fakeModuleBase            = 1;

    EccoEntityOp::EntityOpBridge bridge;
    bridge.AcquireWithFactory(nullptr, &fakeModuleBase, &util);
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::LegacyGamedata, "selects LegacyGamedata when CreateInterface is unavailable");
    Check(bridge.PrivateDataToEdict(ent.pvPrivateData) == &ent, "LegacyGamedata PrivateDataToEdict");

    Check(bridge.Precache(&ent) && legacy.precacheCalls == 1, "LegacyGamedata Precache");

    TraceResult tr{};
    Check(bridge.TraceAttack(&ent, &ent.v, 19.25f, Vector(4.0f, 5.0f, 6.0f), &tr, 99), "LegacyGamedata TraceAttack");
    Check(legacy.traceAttackCalls == 1 && legacy.lastAttacker == &ent.v && std::fabs(legacy.lastDamage - 19.25f) < 0.001f && std::fabs(legacy.lastDir.x - 4.0f) < 0.001f && std::fabs(legacy.lastDir.z - 6.0f) < 0.001f && legacy.lastDamageType == 99,
          "LegacyGamedata TraceAttack forwarded all arguments cleanly");

    int dmgResult = 0;
    Check(bridge.TakeDamage(&ent, nullptr, &ent.v, 33.5f, EccoEntityOp::kDmgGeneric, &dmgResult) && dmgResult == 42 && legacy.takeDamageCalls == 1 && std::fabs(legacy.lastDamage - 33.5f) < 0.001f,
          "LegacyGamedata TakeDamage");

    bool healthResult = false;
    Check(bridge.TakeHealth(&ent, 25.0f, EccoEntityOp::kDmgMedkitHeal, 0, &healthResult) && healthResult && legacy.takeHealthCalls == 1 && legacy.lastDamageType == EccoEntityOp::kDmgMedkitHeal && legacy.lastHealthCap == 0,
          "LegacyGamedata TakeHealth");

    bool armorResult = false;
    Check(bridge.TakeArmor(&ent, 50.0f, EccoEntityOp::kDmgMedkitHeal, 100, &armorResult) && armorResult && legacy.takeArmorCalls == 1 && legacy.lastArmorCap == 100,
          "LegacyGamedata TakeArmor");

    bool isPlayer = false;
    Check(bridge.IsPlayer(&ent, &isPlayer) && isPlayer, "LegacyGamedata IsPlayer true");
    legacy.playerFlag = false;
    Check(bridge.IsPlayer(&ent, &isPlayer) && !isPlayer, "LegacyGamedata IsPlayer false");

    Check(bridge.BeginRevive(&ent, 3.75f) && legacy.beginReviveCalls == 1 && std::fabs(legacy.lastRevive - 3.75f) < 0.001f,
          "LegacyGamedata BeginRevive");
}

void TestHostGoldSrcWithoutGamedataDoesNotUseSvenStaticHeader()
{
    MockSvenHost host;
    edict_t      ent{};
    int          dummy = 0;
    ent.pvPrivateData  = &dummy;
    host.expectedEdict = &ent;
    g_activeSvenHost   = &host;
    g_exposeBaseOnly   = true;

    EccoEntityOp::EntityOpBridge bridge;
    bridge.AcquireWithFactory(&MockCreateInterface, nullptr, nullptr);
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::HostGoldSrc, "stays HostGoldSrc without gamedata");
    Check(!bridge.TakeArmor(&ent, 10.0f, EccoEntityOp::kDmgMedkitHeal, 0), "HostGoldSrc never jumps into Sven static header for TakeArmor");
    Check(!bridge.BeginRevive(&ent, 1.0f), "HostGoldSrc never jumps into Sven static header for BeginRevive");
}

class MockLegacyStaticEntity final : public EccoEntityOp::LegacySvenBaseEntity
{
public:
    int        precacheCalls    = 0;
    int        traceAttackCalls = 0;
    int        takeDamageCalls  = 0;
    int        takeHealthCalls  = 0;
    int        takeArmorCalls   = 0;
    int        beginReviveCalls = 0;
    entvars_t* lastAttacker     = nullptr;
    float      lastDamage       = 0.0f;
    Vector     lastDir          = Vector(0, 0, 0);
    int        lastDamageType   = 0;
    float      lastHealth       = 0.0f;
    int        lastHealthCap    = -1;
    float      lastArmor        = 0.0f;
    int        lastArmorCap     = -1;
    float      lastRevive       = 0.0f;
    bool       playerFlag       = true;

    void _pad0() override {}
    void _pad1() override {}
    void _pad2() override {}

    void Precache() override
    {
        ++precacheCalls;
    }

    void _pad4() override {}
    void _pad5() override {}
    void _pad6() override {}
    void _pad7() override {}
    void _pad8() override {}
    void _pad9() override {}
    void _pad10() override {}
    void _pad11() override {}
    void _pad12() override {}
    void _pad13() override {}
    void _pad14() override {}
    void _pad15() override {}
    void _pad16() override {}
    void _pad17() override {}
    void _pad18() override {}
    void _pad19() override {}

    void TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult*, int bitsDamageType) override
    {
        ++traceAttackCalls;
        lastAttacker   = pevAttacker;
        lastDamage     = flDamage;
        lastDir        = vecDir;
        lastDamageType = bitsDamageType;
    }

    int TakeDamage(entvars_t*, entvars_t* pevAttacker, float flDamage, int bitsDamageType) override
    {
        ++takeDamageCalls;
        lastAttacker   = pevAttacker;
        lastDamage     = flDamage;
        lastDamageType = bitsDamageType;
        return 77;
    }

    bool TakeHealth(float flHealth, int bitsDamageType, int healthCap) override
    {
        ++takeHealthCalls;
        lastHealth     = flHealth;
        lastDamageType = bitsDamageType;
        lastHealthCap  = healthCap;
        return true;
    }

    bool TakeArmor(float flArmor, int bitsDamageType, int armorCap) override
    {
        ++takeArmorCalls;
        lastArmor      = flArmor;
        lastDamageType = bitsDamageType;
        lastArmorCap   = armorCap;
        return true;
    }

    void _pad24() override {}
    void _pad25() override {}
    void _pad26() override {}
    void _pad27() override {}
    void _pad28() override {}
    void _pad29() override {}
    void _pad30() override {}
    void _pad31() override {}
    void _pad32() override {}
    void _pad33() override {}
    void _pad34() override {}
    void _pad35() override {}
    void _pad36() override {}
    void _pad37() override {}
    void _pad38() override {}
    void _pad39() override {}
    void _pad40() override {}
    void _pad41() override {}
    void _pad42() override {}
    void _pad43() override {}
    void _pad44() override {}
    void _pad45() override {}
    void _pad46() override {}
    void _pad47() override {}
    void _pad48() override {}
    void _pad49() override {}
    void _pad50() override {}
    void _pad51() override {}
    void _pad52() override {}
    void _pad53() override {}
    void _pad54() override {}

    bool IsPlayer() override
    {
        return playerFlag;
    }

    void _pad56() override {}
    void _pad57() override {}
    void _pad58() override {}
    void _pad59() override {}
    void _pad60() override {}
    void _pad61() override {}
    void _pad62() override {}
    void _pad63() override {}
    void _pad64() override {}
    void _pad65() override {}
    void _pad66() override {}
    void _pad67() override {}
    void _pad68() override {}
    void _pad69() override {}
    void _pad70() override {}
    void _pad71() override {}
    void _pad72() override {}
    void _pad73() override {}
    void _pad74() override {}
    void _pad75() override {}
    void _pad76() override {}
    void _pad77() override {}
    void _pad78() override {}
    void _pad79() override {}
    void _pad80() override {}
    void _pad81() override {}
    void _pad82() override {}
    void _pad83() override {}
    void _pad84() override {}
    void _pad85() override {}
    void _pad86() override {}
    void _pad87() override {}
    void _pad88() override {}
    void _pad89() override {}
#ifndef _WIN32
    void _pad90_linux() override {}
#endif

    void BeginRevive(float flTimeUntilRevive) override
    {
        ++beginReviveCalls;
        lastRevive = flTimeUntilRevive;
    }
};

meta_gamesymbol_status_t MockResolveSven10257Slots(void* moduleBase, const char* symbolName, uint32_t* outIndex)
{
    if (!moduleBase || !symbolName || !outIndex)
        return META_GAMESYMBOL_INVALID_ARGUMENT;

    if (0 == std::strcmp(symbolName, "CBaseEntity_Precache"))
        *outIndex = 3;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TraceAttack"))
        *outIndex = 20;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TakeDamage"))
        *outIndex = 21;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TakeHealth"))
        *outIndex = 22;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_TakeArmor"))
        *outIndex = 23;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_IsPlayer"))
        *outIndex = 55;
    else if (0 == std::strcmp(symbolName, "CBaseEntity_BeginRevive"))
#ifdef _WIN32
        *outIndex = 90;
#else
        *outIndex = 91;
#endif
    else
        return META_GAMESYMBOL_SYMBOL_NOT_FOUND;

    return META_GAMESYMBOL_OK;
}

void TestLegacyStaticHeaderFallback()
{
    MockLegacyStaticEntity entity;
    edict_t                ent{};
    ent.v.pContainingEntity = &ent;
    entity.pev              = &ent.v;
    ent.pvPrivateData       = &entity;

    // 1. Verify LegacyStaticHeader mode when both CreateInterface and gamedata are absent.
    EccoEntityOp::EntityOpBridge bridge;
    bridge.AcquireWithFactory(nullptr, nullptr, nullptr);
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::LegacyStaticHeader, "falls back to LegacyStaticHeader when neither host nor gamedata exists");
    Check(bridge.PrivateDataToEdict(ent.pvPrivateData) == &ent, "LegacyStaticHeader PrivateDataToEdict");

    Check(bridge.Precache(&ent) && entity.precacheCalls == 1, "LegacyStaticHeader Precache");

    TraceResult tr{};
    Check(bridge.TraceAttack(&ent, &ent.v, 11.5f, Vector(7.0f, 8.0f, 9.0f), &tr, 55), "LegacyStaticHeader TraceAttack");
    Check(entity.traceAttackCalls == 1 && entity.lastAttacker == &ent.v && std::fabs(entity.lastDamage - 11.5f) < 0.001f && std::fabs(entity.lastDir.y - 8.0f) < 0.001f && entity.lastDamageType == 55,
          "LegacyStaticHeader TraceAttack forwarded args");

    int dmgResult = 0;
    Check(bridge.TakeDamage(&ent, nullptr, &ent.v, 44.0f, EccoEntityOp::kDmgGeneric, &dmgResult) && dmgResult == 77 && entity.takeDamageCalls == 1,
          "LegacyStaticHeader TakeDamage");

    bool healthResult = false;
    Check(bridge.TakeHealth(&ent, 35.0f, EccoEntityOp::kDmgMedkitHeal, 120, &healthResult) && healthResult && entity.takeHealthCalls == 1 && entity.lastHealthCap == 120,
          "LegacyStaticHeader TakeHealth");

    bool armorResult = false;
    Check(bridge.TakeArmor(&ent, 60.0f, EccoEntityOp::kDmgMedkitHeal, 180, &armorResult) && armorResult && entity.takeArmorCalls == 1 && entity.lastArmorCap == 180,
          "LegacyStaticHeader TakeArmor");

    bool isPlayer = false;
    Check(bridge.IsPlayer(&ent, &isPlayer) && isPlayer, "LegacyStaticHeader IsPlayer true");
    entity.playerFlag = false;
    Check(bridge.IsPlayer(&ent, &isPlayer) && !isPlayer, "LegacyStaticHeader IsPlayer false");

    Check(bridge.BeginRevive(&ent, 4.5f) && entity.beginReviveCalls == 1 && std::fabs(entity.lastRevive - 4.5f) < 0.001f,
          "LegacyStaticHeader BeginRevive");

    // 2. Verify LegacySvenBaseEntity's actual compiler-generated vtable slots match
    //    svencoop-10257 gamedata slots (3, 20, 21, 22, 23, 55, 90 Win / 91 Linux).
    mutil_funcs_t util{};
    util.pfnResolveGameVFuncIndex               = &MockResolveSven10257Slots;
    int                          fakeModuleBase = 1;
    EccoEntityOp::EntityOpBridge gamedataBridge;
    gamedataBridge.AcquireWithFactory(nullptr, &fakeModuleBase, &util);
    Check(gamedataBridge.GetBackendKind() == EccoEntityOp::BackendKind::LegacyGamedata, "LegacyGamedata selected with svencoop-10257 slots");

    entity.playerFlag = true;
    Check(gamedataBridge.Precache(&ent) && entity.precacheCalls == 2, "slot 3 matches LegacySvenBaseEntity::Precache");
    Check(gamedataBridge.TraceAttack(&ent, &ent.v, 2.0f, Vector(1.0f, 0.0f, 0.0f), &tr, 1) && entity.traceAttackCalls == 2, "slot 20 matches LegacySvenBaseEntity::TraceAttack");
    Check(gamedataBridge.TakeDamage(&ent, nullptr, &ent.v, 5.0f, 0, &dmgResult) && dmgResult == 77 && entity.takeDamageCalls == 2, "slot 21 matches LegacySvenBaseEntity::TakeDamage");
    Check(gamedataBridge.TakeHealth(&ent, 5.0f, 0, 0, &healthResult) && healthResult && entity.takeHealthCalls == 2, "slot 22 matches LegacySvenBaseEntity::TakeHealth");
    Check(gamedataBridge.TakeArmor(&ent, 5.0f, 0, 0, &armorResult) && armorResult && entity.takeArmorCalls == 2, "slot 23 matches LegacySvenBaseEntity::TakeArmor");
    Check(gamedataBridge.IsPlayer(&ent, &isPlayer) && isPlayer, "slot 55 matches LegacySvenBaseEntity::IsPlayer");
    Check(gamedataBridge.BeginRevive(&ent, 1.5f) && entity.beginReviveCalls == 2, "slot 90/91 matches LegacySvenBaseEntity::BeginRevive");
}

void TestUnavailableBackend()
{
    edict_t ent{};
    int     dummy     = 0;
    ent.pvPrivateData = &dummy;

    EccoEntityOp::EntityOpBridge bridge;
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::Unavailable, "fresh bridge starts Unavailable");
    Check(!bridge.Precache(&ent), "Unavailable Precache returns false");
    Check(!bridge.TakeDamage(&ent, nullptr, nullptr, 10.0f, 0), "Unavailable TakeDamage returns false");
    Check(!bridge.TakeHealth(&ent, 10.0f, 0), "Unavailable TakeHealth returns false");
    Check(!bridge.TakeArmor(&ent, 10.0f, 0), "Unavailable TakeArmor returns false");
    bool isPlayer = true;
    Check(!bridge.IsPlayer(&ent, &isPlayer) && !isPlayer, "Unavailable IsPlayer returns false");
    Check(!bridge.BeginRevive(&ent, 1.0f), "Unavailable BeginRevive returns false");

    bridge.AcquireWithFactory(nullptr, nullptr, nullptr);
    bridge.Reset();
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::Unavailable, "Reset returns bridge to Unavailable");
    Check(!bridge.Precache(&ent), "Reset bridge Precache returns false");
}

#if defined(_WIN64) || defined(__x86_64__) || defined(__LP64__)
void Test64BitDisablesLegacyFallback()
{
    edict_t ent{};
    int     dummy     = 0;
    ent.pvPrivateData = &dummy;

    mutil_funcs_t util{};
    util.pfnResolveGameVFuncIndex = &MockResolveVFuncIndex;
    int fakeModuleBase            = 1;

    EccoEntityOp::EntityOpBridge bridge;
    bridge.AcquireWithFactory(nullptr, &fakeModuleBase, &util);
    Check(bridge.GetBackendKind() == EccoEntityOp::BackendKind::Unavailable, "64-bit disables legacy gamedata and static header fallback");
    Check(!bridge.Precache(&ent), "64-bit Unavailable Precache returns false");
    Check(!bridge.TakeDamage(&ent, nullptr, nullptr, 10.0f, 0), "64-bit Unavailable TakeDamage returns false");
    Check(!bridge.TakeHealth(&ent, 10.0f, 0), "64-bit Unavailable TakeHealth returns false");
    Check(!bridge.TakeArmor(&ent, 10.0f, 0), "64-bit Unavailable TakeArmor returns false");
    bool isPlayer = true;
    Check(!bridge.IsPlayer(&ent, &isPlayer) && !isPlayer, "64-bit Unavailable IsPlayer returns false");
    Check(!bridge.BeginRevive(&ent, 1.0f), "64-bit Unavailable BeginRevive returns false");
}
#endif

} // namespace

int main()
{
    TestHostSvenCoop();
    TestHostGoldSrcWithoutGamedataDoesNotUseSvenStaticHeader();
#if !defined(_WIN64) && !defined(__x86_64__) && !defined(__LP64__)
    TestHostGoldSrcWithSvenFallback();
    TestLegacyGamedataFallback();
    TestLegacyStaticHeaderFallback();
#else
    Test64BitDisablesLegacyFallback();
#endif
    TestUnavailableBackend();
    std::puts("Ecco EntityOpBridge unit tests passed.");
    return 0;
}
