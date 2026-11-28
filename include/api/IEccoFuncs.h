#pragma once
#include "IPlayerStorageItem.h"
#include "IEccoBaseExcutor.h"
#include "HookDef.h"
#include <extdll.h>

class IEccoFuncs
{
public:
    virtual void     GetPlayerSteamId(edict_t* pent, char* dest)       = 0;
    virtual edict_t* GetPlayerBySteamId(const char* steamid)           = 0;
    virtual bool     IsValidPlayer(edict_t* pentPlayer)                = 0;
    virtual void     GetGameDir(char* dest)                            = 0;
    virtual void     FakeClientCommand(edict_t* pent, const char* cmd) = 0;
    virtual edict_t* PrivateToEdict(void* pPrivate)                    = 0;

    virtual IPlayerStorageItem* GetPlayerItem(int index)  = 0;
    virtual IEccoBaseExcutor*   GetMenuExcutor(int index) = 0;

    virtual void ClientPrintf(edict_t* target, unsigned int hud, const char* text) = 0;
    virtual void ClientPrintfAll(unsigned int hud, const char* text)               = 0;

    virtual void AddHook(Hook_Type type, void* func)    = 0;
    virtual void RemoveHook(Hook_Type type, void* func) = 0;

    //旧接口没有目标容量，结果最多复制 ECCO_LEGACY_TRANSLATION_SIZE - 1 字节，请改用 GetTranslationEx
    [[deprecated("Use GetTranslationEx")]] virtual void GetTranslation(edict_t* pent, const char* code, char* dest) = 0;

    //最多写入 dest_size - 1 字节并补 '\0'；返回完整译文长度，大于等于 dest_size 表示被截断
    virtual size_t GetTranslationEx(edict_t* pent, const char* code, char* dest, size_t dest_size) = 0;
};

constexpr size_t ECCO_LEGACY_TRANSLATION_SIZE = 512;