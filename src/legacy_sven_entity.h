#pragma once

#include <extdll.h>

namespace EccoEntityOp
{

// Last-resort fixed 32-bit Sven Co-op CBaseEntity virtual-table layout
// (Sven Co-op 5.26 / build 10257).
//
// Used only on 32-bit x86 builds when neither the server DLL's
// GoldSrcEntityOpExt interface nor Metamod's GoldSrc_VibeSignatures gamedata
// is available. No virtual destructor is declared because GoldSrc/Sven Co-op's
// CBaseEntity does not have one (keeping slots 0..55 identical on Win32 and
// Linux i386, with +1 slot for BeginRevive on Linux).
class LegacySvenBaseEntity
{
public:
    entvars_t* pev;

    // Slots 0..2
    virtual void _pad0() = 0;
    virtual void _pad1() = 0;
    virtual void _pad2() = 0;

    // Slot 3
    virtual void Precache() = 0;

    // Slots 4..19
    virtual void _pad4()  = 0;
    virtual void _pad5()  = 0;
    virtual void _pad6()  = 0;
    virtual void _pad7()  = 0;
    virtual void _pad8()  = 0;
    virtual void _pad9()  = 0;
    virtual void _pad10() = 0;
    virtual void _pad11() = 0;
    virtual void _pad12() = 0;
    virtual void _pad13() = 0;
    virtual void _pad14() = 0;
    virtual void _pad15() = 0;
    virtual void _pad16() = 0;
    virtual void _pad17() = 0;
    virtual void _pad18() = 0;
    virtual void _pad19() = 0;

    // Slots 20..23
    virtual void TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult* traceResult, int bitsDamageType) = 0;
    virtual int  TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType)                  = 0;
    virtual bool TakeHealth(float flHealth, int bitsDamageType, int health_cap)                                                   = 0;
    virtual bool TakeArmor(float flArmor, int bitsDamageType, int armor_cap)                                                      = 0;

    // Slots 24..54
    virtual void _pad24() = 0;
    virtual void _pad25() = 0;
    virtual void _pad26() = 0;
    virtual void _pad27() = 0;
    virtual void _pad28() = 0;
    virtual void _pad29() = 0;
    virtual void _pad30() = 0;
    virtual void _pad31() = 0;
    virtual void _pad32() = 0;
    virtual void _pad33() = 0;
    virtual void _pad34() = 0;
    virtual void _pad35() = 0;
    virtual void _pad36() = 0;
    virtual void _pad37() = 0;
    virtual void _pad38() = 0;
    virtual void _pad39() = 0;
    virtual void _pad40() = 0;
    virtual void _pad41() = 0;
    virtual void _pad42() = 0;
    virtual void _pad43() = 0;
    virtual void _pad44() = 0;
    virtual void _pad45() = 0;
    virtual void _pad46() = 0;
    virtual void _pad47() = 0;
    virtual void _pad48() = 0;
    virtual void _pad49() = 0;
    virtual void _pad50() = 0;
    virtual void _pad51() = 0;
    virtual void _pad52() = 0;
    virtual void _pad53() = 0;
    virtual void _pad54() = 0;

    // Slot 55
    virtual bool IsPlayer() = 0;

    // Slots 56..89
    virtual void _pad56() = 0;
    virtual void _pad57() = 0;
    virtual void _pad58() = 0;
    virtual void _pad59() = 0;
    virtual void _pad60() = 0;
    virtual void _pad61() = 0;
    virtual void _pad62() = 0;
    virtual void _pad63() = 0;
    virtual void _pad64() = 0;
    virtual void _pad65() = 0;
    virtual void _pad66() = 0;
    virtual void _pad67() = 0;
    virtual void _pad68() = 0;
    virtual void _pad69() = 0;
    virtual void _pad70() = 0;
    virtual void _pad71() = 0;
    virtual void _pad72() = 0;
    virtual void _pad73() = 0;
    virtual void _pad74() = 0;
    virtual void _pad75() = 0;
    virtual void _pad76() = 0;
    virtual void _pad77() = 0;
    virtual void _pad78() = 0;
    virtual void _pad79() = 0;
    virtual void _pad80() = 0;
    virtual void _pad81() = 0;
    virtual void _pad82() = 0;
    virtual void _pad83() = 0;
    virtual void _pad84() = 0;
    virtual void _pad85() = 0;
    virtual void _pad86() = 0;
    virtual void _pad87() = 0;
    virtual void _pad88() = 0;
    virtual void _pad89() = 0;
#ifndef _WIN32
    // Slot 90 on Linux i386
    virtual void _pad90_linux() = 0;
#endif

    // Slot 90 on Win32 / Slot 91 on Linux i386
    virtual void BeginRevive(float flTimeUntilRevive) = 0;
};

} // namespace EccoEntityOp
