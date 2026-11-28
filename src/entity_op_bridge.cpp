#include "entity_op_bridge.h"

#include <cstddef>

#include "legacy_sven_entity.h"

namespace EccoEntityOp
{

namespace
{

#if defined(_WIN32) && !defined(_WIN64)
#    define ECCO_ENTITY_THISCALL __thiscall
#else
#    define ECCO_ENTITY_THISCALL
#endif

#if !defined(_WIN64) && !defined(__x86_64__) && !defined(__LP64__)
constexpr bool kAllowLegacyVFuncFallback = true;
#else
constexpr bool kAllowLegacyVFuncFallback = false;
#endif

void* ResolveVTableEntry(void* privateData, uint32_t slot) noexcept
{
    if (!privateData)
        return nullptr;

    void* const* vtable = *reinterpret_cast<void* const* const*>(privateData);
    if (!vtable)
        return nullptr;

    return vtable[slot];
}

void ResolveSlot(void* serverBase, mutil_funcs_t* metaUtil, const char* symbolName, std::optional<uint32_t>& outSlot) noexcept
{
    outSlot.reset();
    if (!serverBase || !metaUtil || !metaUtil->pfnResolveGameVFuncIndex || !symbolName)
        return;

    uint32_t slot = 0;
    if (metaUtil->pfnResolveGameVFuncIndex(serverBase, symbolName, &slot) == META_GAMESYMBOL_OK)
        outSlot = slot;
}

} // namespace

const char* BackendKindName(BackendKind kind) noexcept
{
    switch (kind)
    {
        case BackendKind::HostSvenCoop:
            return "host-svencoop-entity-op";
        case BackendKind::HostGoldSrc:
            return "host-goldsrc-entity-op";
        case BackendKind::LegacyGamedata:
            return "legacy-gamedata-vfunc";
        case BackendKind::LegacyStaticHeader:
            return "legacy-static-header";
        case BackendKind::Unavailable:
        default:
            return "unavailable";
    }
}

void EntityOpBridge::Reset() noexcept
{
    m_backend  = BackendKind::Unavailable;
    m_baseHost = nullptr;
    m_svenHost = nullptr;
    m_slots    = VFuncSlots{};
}

void EntityOpBridge::Acquire(mutil_funcs_t* metaUtil) noexcept
{
    Reset();
    if (!metaUtil)
        return;

    CreateInterfaceFn createInterface = nullptr;
    if (metaUtil->pfnGetGameDllHandle && metaUtil->pfnGetProcAddress)
    {
        DLHANDLE serverHandle = metaUtil->pfnGetGameDllHandle();
        if (serverHandle)
        {
            createInterface = reinterpret_cast<CreateInterfaceFn>(
                metaUtil->pfnGetProcAddress(serverHandle, CREATEINTERFACE_PROCNAME));
        }
    }

    void* serverBase = metaUtil->pfnGetGameDllBase ? metaUtil->pfnGetGameDllBase() : nullptr;
    AcquireWithFactory(createInterface, serverBase, metaUtil);
}

void EntityOpBridge::AcquireWithFactory(CreateInterfaceFn createInterface, void* serverBase, mutil_funcs_t* metaUtil) noexcept
{
    Reset();

    if (createInterface)
    {
        int             returnCode = 0;
        IBaseInterface* rawSven    = createInterface(goldsrcext::svencoop::kSvenCoopEntityOpExtInterfaceName, &returnCode);
        if (rawSven)
        {
            m_svenHost = static_cast<goldsrcext::svencoop::ISvenCoopEntityOpExt*>(rawSven);
            m_baseHost = m_svenHost;
            m_backend  = BackendKind::HostSvenCoop;
            return;
        }

        returnCode              = 0;
        IBaseInterface* rawBase = createInterface(goldsrcext::kGoldSrcEntityOpExtInterfaceName, &returnCode);
        if (rawBase)
        {
            m_baseHost = static_cast<goldsrcext::IGoldSrcEntityOpExt*>(rawBase);
            m_backend  = BackendKind::HostGoldSrc;
        }
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (serverBase && metaUtil && metaUtil->pfnResolveGameVFuncIndex)
        {
            if (!m_baseHost)
            {
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_Precache", m_slots.precache);
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_TraceAttack", m_slots.traceAttack);
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_TakeDamage", m_slots.takeDamage);
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_TakeHealth", m_slots.takeHealth);
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_IsPlayer", m_slots.isPlayer);
            }
            if (!m_svenHost)
            {
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_TakeArmor", m_slots.takeArmor);
                ResolveSlot(serverBase, metaUtil, "CBaseEntity_BeginRevive", m_slots.beginRevive);
            }

            if (m_backend == BackendKind::Unavailable && m_slots.Any())
                m_backend = BackendKind::LegacyGamedata;
        }

        if (m_backend == BackendKind::Unavailable)
            m_backend = BackendKind::LegacyStaticHeader;
    }
    else
    {
        (void)serverBase;
        (void)metaUtil;
    }
}

edict_t* EntityOpBridge::PrivateDataToEdict(const void* privateData) const noexcept
{
    if (!privateData)
        return nullptr;

    if (m_baseHost)
        return m_baseHost->PrivateDataToEdict(privateData);

    constexpr size_t        kOffsetEntvars = sizeof(void*);
    const entvars_t* const* pevPtr         = reinterpret_cast<const entvars_t* const*>(static_cast<const char*>(privateData) + kOffsetEntvars);
    return (pevPtr && *pevPtr) ? (*pevPtr)->pContainingEntity : nullptr;
}

bool EntityOpBridge::Precache(edict_t* pent) const noexcept
{
    if (!pent || !pent->pvPrivateData)
        return false;

    if (m_baseHost)
    {
        m_baseHost->Precache(pent);
        return true;
    }

    if (m_slots.precache.has_value())
    {
        using Fn = void(ECCO_ENTITY_THISCALL*)(void* pThis);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.precache));
        if (!fn)
            return false;

        fn(pent->pvPrivateData);
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->Precache();
            return true;
        }
    }

    return false;
}

bool EntityOpBridge::TraceAttack(edict_t* pent, entvars_t* attacker, float damage, Vector direction, TraceResult* traceResult, int bitsDamageType) const noexcept
{
    if (!pent || !pent->pvPrivateData)
        return false;

    if (m_baseHost)
    {
        const float dir[3] = {direction.x, direction.y, direction.z};
        m_baseHost->TraceAttack(pent, attacker, damage, dir, traceResult, bitsDamageType);
        return true;
    }

    if (m_slots.traceAttack.has_value())
    {
        using Fn = void(ECCO_ENTITY_THISCALL*)(void* pThis, entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult* traceResult, int bitsDamageType);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.traceAttack));
        if (!fn)
            return false;

        fn(pent->pvPrivateData, attacker, damage, direction, traceResult, bitsDamageType);
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->TraceAttack(attacker, damage, direction, traceResult, bitsDamageType);
            return true;
        }
    }

    return false;
}

bool EntityOpBridge::TakeDamage(edict_t* pent, entvars_t* inflictor, entvars_t* attacker, float damage, int bitsDamageType, int* outResult) const noexcept
{
    if (!pent || !pent->pvPrivateData)
        return false;

    if (m_baseHost)
    {
        const int result = m_baseHost->TakeDamage(pent, inflictor, attacker, damage, bitsDamageType);
        if (outResult)
            *outResult = result;
        return true;
    }

    if (m_slots.takeDamage.has_value())
    {
        using Fn = int(ECCO_ENTITY_THISCALL*)(void* pThis, entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.takeDamage));
        if (!fn)
            return false;

        const int result = fn(pent->pvPrivateData, inflictor, attacker, damage, bitsDamageType);
        if (outResult)
            *outResult = result;
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            const int result = static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->TakeDamage(inflictor, attacker, damage, bitsDamageType);
            if (outResult)
                *outResult = result;
            return true;
        }
    }

    return false;
}

bool EntityOpBridge::TakeHealth(edict_t* pent, float health, int bitsDamageType, int healthCap, bool* outResult) const noexcept
{
    if (!pent || !pent->pvPrivateData)
        return false;

    if (m_svenHost)
    {
        const bool result = m_svenHost->TakeHealthCap(pent, health, bitsDamageType, healthCap);
        if (outResult)
            *outResult = result;
        return true;
    }

    if (m_baseHost)
    {
        const bool result = m_baseHost->TakeHealth(pent, health, bitsDamageType);
        if (outResult)
            *outResult = result;
        return true;
    }

    if (m_slots.takeHealth.has_value())
    {
        using Fn = bool(ECCO_ENTITY_THISCALL*)(void* pThis, float flHealth, int bitsDamageType, int healthCap);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.takeHealth));
        if (!fn)
            return false;

        const bool result = fn(pent->pvPrivateData, health, bitsDamageType, healthCap);
        if (outResult)
            *outResult = result;
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            const bool result = static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->TakeHealth(health, bitsDamageType, healthCap);
            if (outResult)
                *outResult = result;
            return true;
        }
    }

    return false;
}

bool EntityOpBridge::TakeArmor(edict_t* pent, float armor, int bitsDamageType, int armorCap, bool* outResult) const noexcept
{
    if (!pent || !pent->pvPrivateData)
        return false;

    if (m_svenHost)
    {
        const bool result = m_svenHost->TakeArmor(pent, armor, bitsDamageType, armorCap);
        if (outResult)
            *outResult = result;
        return true;
    }

    if (m_slots.takeArmor.has_value())
    {
        using Fn = bool(ECCO_ENTITY_THISCALL*)(void* pThis, float flArmor, int bitsDamageType, int armorCap);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.takeArmor));
        if (!fn)
            return false;

        const bool result = fn(pent->pvPrivateData, armor, bitsDamageType, armorCap);
        if (outResult)
            *outResult = result;
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            const bool result = static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->TakeArmor(armor, bitsDamageType, armorCap);
            if (outResult)
                *outResult = result;
            return true;
        }
    }

    return false;
}

bool EntityOpBridge::IsPlayer(const edict_t* pent, bool* outResult) const noexcept
{
    if (!outResult)
        return false;
    *outResult = false;

    if (!pent || !pent->pvPrivateData)
        return true;

    if (m_baseHost)
    {
        *outResult = m_baseHost->IsPlayer(pent);
        return true;
    }

    if (m_slots.isPlayer.has_value())
    {
        using Fn = bool(ECCO_ENTITY_THISCALL*)(void* pThis);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.isPlayer));
        if (!fn)
            return false;

        *outResult = fn(pent->pvPrivateData);
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            *outResult = static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->IsPlayer();
            return true;
        }
    }

    return false;
}

bool EntityOpBridge::BeginRevive(edict_t* pent, float timeUntilRevive) const noexcept
{
    if (!pent || !pent->pvPrivateData)
        return false;

    if (m_svenHost)
    {
        m_svenHost->BeginRevive(pent, timeUntilRevive);
        return true;
    }

    if (m_slots.beginRevive.has_value())
    {
        using Fn = void(ECCO_ENTITY_THISCALL*)(void* pThis, float flTimeUntilRevive);
        auto fn  = reinterpret_cast<Fn>(ResolveVTableEntry(pent->pvPrivateData, *m_slots.beginRevive));
        if (!fn)
            return false;

        fn(pent->pvPrivateData, timeUntilRevive);
        return true;
    }

    if constexpr (kAllowLegacyVFuncFallback)
    {
        if (m_backend == BackendKind::LegacyGamedata || m_backend == BackendKind::LegacyStaticHeader)
        {
            static_cast<LegacySvenBaseEntity*>(pent->pvPrivateData)->BeginRevive(timeUntilRevive);
            return true;
        }
    }

    return false;
}

EntityOpBridge& GetEntityOpBridge() noexcept
{
    static EntityOpBridge s_bridge;
    return s_bridge;
}

} // namespace EccoEntityOp
