#pragma once

#include <cstdint>
#include <optional>

#include <extdll.h>
#include <meta_api.h>
#include <interface.h>

#include <GoldSrcExt/entity_op_ext.h>
#include <GoldSrcExt/svencoop/server/entity_op_ext.h>

namespace EccoEntityOp
{

inline constexpr int kDmgGeneric    = 0;
inline constexpr int kDmgMedkitHeal = 1 << 25;

enum class BackendKind
{
    Unavailable,
    HostSvenCoop,
    HostGoldSrc,
    LegacyGamedata,
    LegacyStaticHeader,
};

struct VFuncSlots
{
    std::optional<uint32_t> precache;
    std::optional<uint32_t> traceAttack;
    std::optional<uint32_t> takeDamage;
    std::optional<uint32_t> takeHealth;
    std::optional<uint32_t> takeArmor;
    std::optional<uint32_t> isPlayer;
    std::optional<uint32_t> beginRevive;

    bool Any() const noexcept
    {
        return precache.has_value() || traceAttack.has_value() || takeDamage.has_value() || takeHealth.has_value() || takeArmor.has_value() || isPlayer.has_value() || beginRevive.has_value();
    }
};

const char* BackendKindName(BackendKind kind) noexcept;

class EntityOpBridge
{
public:
    void Reset() noexcept;
    void Acquire(mutil_funcs_t* metaUtil) noexcept;
    void AcquireWithFactory(CreateInterfaceFn createInterface, void* serverBase, mutil_funcs_t* metaUtil) noexcept;

    BackendKind       GetBackendKind() const noexcept { return m_backend; }
    const VFuncSlots& GetSlots() const noexcept { return m_slots; }

    edict_t* PrivateDataToEdict(const void* privateData) const noexcept;
    bool     Precache(edict_t* pent) const noexcept;
    bool     TraceAttack(edict_t* pent, entvars_t* attacker, float damage, Vector direction, TraceResult* traceResult, int bitsDamageType) const noexcept;
    bool     TakeDamage(edict_t* pent, entvars_t* inflictor, entvars_t* attacker, float damage, int bitsDamageType, int* outResult = nullptr) const noexcept;
    bool     TakeHealth(edict_t* pent, float health, int bitsDamageType, int healthCap = 0, bool* outResult = nullptr) const noexcept;
    bool     TakeArmor(edict_t* pent, float armor, int bitsDamageType, int armorCap = 0, bool* outResult = nullptr) const noexcept;
    bool     IsPlayer(const edict_t* pent, bool* outResult) const noexcept;
    bool     BeginRevive(edict_t* pent, float timeUntilRevive) const noexcept;

private:
    BackendKind                                 m_backend  = BackendKind::Unavailable;
    goldsrcext::IGoldSrcEntityOpExt*            m_baseHost = nullptr;
    goldsrcext::svencoop::ISvenCoopEntityOpExt* m_svenHost = nullptr;
    VFuncSlots                                  m_slots{};
};

EntityOpBridge& GetEntityOpBridge() noexcept;

} // namespace EccoEntityOp
