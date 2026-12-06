#include <extdll.h>
#include <meta_api.h>

#include "api/HookDef.h"
#include "config/CConfig.h"
#include "lang/lang.h"
#include "menu/MenuParser.h"
#include "menu/executor/CEccoBackExecutor.h"
#include "menu/executor/CEccoScriptExecutor.h"
#include "menu/executor/CEccoTextMenuExecutor.h"
#include "meta_utility.h"
#include "plugin/plugin_system.h"
#include "scripts/CEccoScriptItem.h"
#include "scripts/script_system.h"
#include "storage/CPlayerStorageItem.h"
#include "storage/Storage.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>
#ifndef _WIN32
#    include <sys/stat.h>
#    include <unistd.h>
#endif

enginefuncs_t                 g_engfuncs{};
static globalvars_t           s_globals{};
globalvars_t*                 gpGlobals = &s_globals;
static mutil_funcs_t          s_metaUtilFuncs{};
mutil_funcs_t*                gpMetaUtilFuncs = &s_metaUtilFuncs;
plugin_info_t                 Plugin_info{};
int                           g_msgShowMenu  = 100;
int                           g_msgTextMsg   = 101;
bool                          g_bIsSeriesMap = false;
std::vector<CEccoScriptItem*> g_aryEccoScriptItems;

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

std::string              g_mockGameDir;
float                    g_mockTime  = 10.0f;
int                      g_logErrors = 0;
int                      g_evalCalls = 0;
std::vector<std::string> g_cmdArgs;

constexpr int kMockMaxEntities = 64;
edict_t       g_edicts[kMockMaxEntities]{};
std::string   g_infoBuffers[kMockMaxEntities];
char          g_stringArena[4096]{};
size_t        g_stringArenaUsed = 1;

string_t AllocMockString(const std::string& text)
{
    const size_t needed = text.size() + 1;
    Check(g_stringArenaUsed + needed <= sizeof(g_stringArena), "mock string arena capacity");
    const size_t offset = g_stringArenaUsed;
    std::memcpy(g_stringArena + offset, text.c_str(), needed);
    g_stringArenaUsed += needed;
    return static_cast<string_t>(offset);
}

void MockLog(plid_t, const char*, ...) {}
void MockLogError(plid_t, const char*, ...)
{
    ++g_logErrors;
}
void MockAlert(ALERT_TYPE, const char*, ...) {}

const char* MockGetGameInfo(plid_t, ginfo_t type)
{
    if (type == GINFO_GAMEDIR)
        return g_mockGameDir.c_str();
    return "";
}

float MockTime()
{
    return g_mockTime;
}

int MockIndexOfEdict(const edict_t* pEdict)
{
    if (!pEdict)
        return 0;
    const std::ptrdiff_t diff = pEdict - g_edicts;
    if (diff < 0 || diff >= kMockMaxEntities)
        return 0;
    return static_cast<int>(diff);
}

edict_t* MockPEntityOfEntIndex(int iEntIndex)
{
    if (iEntIndex < 0 || iEntIndex >= kMockMaxEntities)
        return nullptr;
    return &g_edicts[iEntIndex];
}

int MockEntOffsetOfPEntity(const edict_t* pEdict)
{
    const int idx = MockIndexOfEdict(pEdict);
    return idx * static_cast<int>(sizeof(edict_t));
}

edict_t* MockPEntityOfEntOffset(int iEntOffset)
{
    if (iEntOffset < 0)
        return nullptr;
    const int idx = iEntOffset / static_cast<int>(sizeof(edict_t));
    return MockPEntityOfEntIndex(idx);
}

entvars_t* MockGetVarsOfEnt(edict_t* pEdict)
{
    return pEdict ? &pEdict->v : nullptr;
}

const char* MockCmdArgv(int argc)
{
    if (argc < 0 || static_cast<size_t>(argc) >= g_cmdArgs.size())
        return "";
    return g_cmdArgs[static_cast<size_t>(argc)].c_str();
}

int MockCmdArgc()
{
    return static_cast<int>(g_cmdArgs.size());
}

char* MockGetInfoKeyBuffer(edict_t* e)
{
    const int idx = MockIndexOfEdict(e);
    return g_infoBuffers[idx].data();
}

char* MockInfoKeyValue(char* infobuffer, char* key)
{
    if (!infobuffer || !key)
        return const_cast<char*>("");
    if (std::strcmp(key, "*sid") == 0)
        return infobuffer;
    return const_cast<char*>("");
}

void MockMessageBegin(int, int, const float*, edict_t*) {}
void MockMessageEnd() {}
void MockWriteByte(int) {}
void MockWriteChar(int) {}
void MockWriteShort(int) {}
void MockWriteLong(int) {}
void MockWriteString(const char*) {}

void InitMockEngine(const std::filesystem::path& gameDir)
{
    g_mockGameDir         = gameDir.string();
    s_globals.pStringBase = g_stringArena;
    s_globals.time        = 10.0f;
    s_globals.maxClients  = 32;

    g_engfuncs.pfnTime               = MockTime;
    g_engfuncs.pfnIndexOfEdict       = MockIndexOfEdict;
    g_engfuncs.pfnPEntityOfEntIndex  = MockPEntityOfEntIndex;
    g_engfuncs.pfnEntOffsetOfPEntity = MockEntOffsetOfPEntity;
    g_engfuncs.pfnPEntityOfEntOffset = MockPEntityOfEntOffset;
    g_engfuncs.pfnGetVarsOfEnt       = MockGetVarsOfEnt;
    g_engfuncs.pfnCmd_Argv           = MockCmdArgv;
    g_engfuncs.pfnCmd_Argc           = MockCmdArgc;
    g_engfuncs.pfnGetInfoKeyBuffer   = MockGetInfoKeyBuffer;
    g_engfuncs.pfnInfoKeyValue       = MockInfoKeyValue;
    g_engfuncs.pfnMessageBegin       = MockMessageBegin;
    g_engfuncs.pfnMessageEnd         = MockMessageEnd;
    g_engfuncs.pfnWriteByte          = MockWriteByte;
    g_engfuncs.pfnWriteChar          = MockWriteChar;
    g_engfuncs.pfnWriteShort         = MockWriteShort;
    g_engfuncs.pfnWriteLong          = MockWriteLong;
    g_engfuncs.pfnWriteString        = MockWriteString;
    g_engfuncs.pfnAlertMessage       = MockAlert;

    s_metaUtilFuncs.pfnLogConsole   = MockLog;
    s_metaUtilFuncs.pfnLogMessage   = MockLog;
    s_metaUtilFuncs.pfnLogError     = MockLogError;
    s_metaUtilFuncs.pfnLogDeveloper = MockLog;
    s_metaUtilFuncs.pfnGetGameInfo  = MockGetGameInfo;
}

edict_t* SetupPlayer(int slot, const std::string& name, const std::string& steamId)
{
    Check(slot >= 1 && slot < kMockMaxEntities, "valid mock player slot");
    g_edicts[slot]           = edict_t{};
    g_edicts[slot].v.flags   = FL_CLIENT;
    g_edicts[slot].v.netname = AllocMockString(name);
    g_infoBuffers[slot]      = steamId;
    return &g_edicts[slot];
}

void WriteTextFile(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Check(out.is_open(), "write text fixture");
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    Check(out.good(), "flush text fixture");
}

struct RawSaveData
{
    char               SteamId[24];
    int                Credits;
    char               Lang[16];
    short              Admin;
    unsigned long long Flags;
};

void WriteRawBytes(const std::filesystem::path& path, const void* data, size_t size)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Check(out.is_open(), "write raw save fixture");
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.close();
    Check(out.good(), "flush raw save fixture");
}

// Issue #7: menuselect interception only while player views active non-expired Ecco menu
void TestIssue7MenuSelectInterception()
{
    GetEccoConfig()->BuyMenu.KeepOpenTime       = 10.0f;
    GetEccoConfig()->BuyMenu.ReOpenMenuAfterBuy = false;
    GetEccoConfig()->StorePlayerScore           = 2;
    GetEccoConfig()->SaveDelayTime              = 30.0f;
    GetEccoConfig()->PlayerStartScore           = 500;

    edict_t* player = SetupPlayer(1, "Alice", "STEAM_0_1_1001");
    StorageClientPutinServerHandle(player);
    auto* storage = GetPlayerStorageItem(player);
    Check(storage != nullptr, "issue7 storage created");
    storage->SetCredits(500);

    CEccoTextMenuExecutor menu;
    menu.m_szId = "root";
    CEccoScriptExecutor item;
    item.m_szId    = "item_a";
    item.m_iCost   = 100;
    item.m_pParent = &menu;
    menu.AddItem(&item);

    // 1. Menu not opened -> must not intercept menuselect
    g_mockTime = 100.0f;
    g_cmdArgs  = {"menuselect", "1"};
    Check(!TextMenuClientCommandHook(player), "issue7 does not intercept menuselect when menu is closed");

    // 2. Open menu -> intercepts menuselect and purchases item
    g_evalCalls = 0;
    menu.Excute(player, 0);
    Check(menu.IsPlayerViewing(player), "issue7 menu marked viewing after open");
    g_mockTime = 105.0f;
    g_cmdArgs  = {"menuselect", "1"};
    Check(TextMenuClientCommandHook(player), "issue7 intercepts menuselect while menu is open");
    Check(g_evalCalls == 1 && storage->GetCredits() == 400, "issue7 purchase executed and deducted credits");

    // 3. ReOpenMenuAfterBuy is false -> after selection menu is closed, next menuselect passes through
    g_cmdArgs = {"menuselect", "1"};
    Check(!TextMenuClientCommandHook(player), "issue7 does not intercept menuselect after menu closed by selection");

    // 4. Open menu again, let it expire past KeepOpenTime -> must not intercept menuselect
    menu.Excute(player, 0);
    Check(menu.IsPlayerViewing(player), "issue7 menu viewing before timeout");
    g_mockTime = 120.0f; // > 105 + 10
    g_cmdArgs  = {"menuselect", "1"};
    Check(!TextMenuClientCommandHook(player), "issue7 does not intercept menuselect after timeout");
    Check(g_evalCalls == 1 && storage->GetCredits() == 400, "issue7 expired menu does not execute item");

    StorageClientDisconnectHandle(player);
}

// Issue #8: failed save preserves dirty flag, protects existing valid save via atomic write,
// and retains offline pending save snapshots across disconnect / map end until writable again.
void TestIssue8FailedSaveRetainsDirty(const std::filesystem::path& storeDir)
{
    GetEccoConfig()->StorePlayerScore = 2;
    GetEccoConfig()->SaveDelayTime    = 30.0f;
    GetEccoConfig()->PlayerStartScore = 100;

    // 1. Online periodic flush failure retains dirty and retries cleanly
    {
        const std::string           steamId  = "STEAM_0_1_1008";
        const std::filesystem::path savePath = storeDir / steamId;
        std::error_code             ec;
        std::filesystem::remove_all(savePath, ec);

        edict_t* player = SetupPlayer(2, "Bob", steamId);
        StorageClientPutinServerHandle(player);
        auto* storage = GetPlayerStorageItem(player);
        Check(storage != nullptr && !storage->IsDirty(), "issue8 initial save succeeded and cleared dirty");

        // Simulate write failure by replacing the save file with a directory of the same name.
        std::filesystem::remove(savePath, ec);
        std::filesystem::create_directory(savePath, ec);
        Check(std::filesystem::is_directory(savePath), "issue8 created blocking directory");

        storage->SetCredits(777);
        Check(storage->IsDirty(), "issue8 dirty set after credits update");
        const int errorsBefore = g_logErrors;
        StorageFlushAllDirty();
        Check(storage->IsDirty(), "issue8 dirty retained when flush write fails");
        Check(g_logErrors > errorsBefore, "issue8 write failure logged error");

        // Restore writability and retry next periodic flush.
        std::filesystem::remove_all(savePath, ec);
        StorageFlushAllDirty();
        Check(!storage->IsDirty(), "issue8 dirty cleared after flush succeeds");

        // Reload from disk and verify persisted value.
        StorageMapEndHandle();
        StorageClientPutinServerHandle(player);
        auto* reloaded = GetPlayerStorageItem(player);
        Check(reloaded != nullptr && reloaded->GetCredits() == 777, "issue8 persisted credits after recovery");
        StorageClientDisconnectHandle(player);
    }

    // 2. Final flush failure on disconnect retains snapshot (no dangling edict) and atomic write preserves previous valid save
    {
        const std::string           steamId  = "STEAM_0_1_1008B";
        const std::filesystem::path savePath = storeDir / steamId;
        std::error_code             ec;
        std::filesystem::remove_all(savePath, ec);

        edict_t* player = SetupPlayer(2, "BobDisconnect", steamId);
        StorageClientPutinServerHandle(player);
        auto* storage = GetPlayerStorageItem(player);
        Check(storage != nullptr, "issue8b player loaded");
        storage->SetCredits(500);
        storage->FlushData();
        Check(!storage->IsDirty(), "issue8b baseline 500 saved");

        // Lock / block replacement while keeping the previous valid save intact on disk.
#ifdef _WIN32
        HANDLE lockHandle = CreateFileW(savePath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Check(lockHandle != INVALID_HANDLE_VALUE, "issue8b acquired exclusive lock on save file");
#else
        const bool canBlockDir = (geteuid() != 0);
        if (canBlockDir)
            Check(::chmod(storeDir.c_str(), 0555) == 0, "issue8b made storeDir read-only");
#endif

#if defined(_WIN32)
        const bool blockedWrite = true;
#else
        const bool blockedWrite = canBlockDir;
#endif
        if (blockedWrite)
        {
            storage->SetCredits(999);
            StorageClientDisconnectHandle(player);
            Check(GetPlayerStorageItem(player) == nullptr, "issue8b online item destroyed on disconnect");
            Check(StoragePendingSaveCount() == 1, "issue8b failed disconnect flush queued offline snapshot");

            // Release lock and inspect on-disk file BEFORE next flush -> previous valid 500 must be intact (not truncated).
#ifdef _WIN32
            CloseHandle(lockHandle);
            lockHandle = INVALID_HANDLE_VALUE;
#else
            Check(::chmod(storeDir.c_str(), 0755) == 0, "issue8b restored storeDir writable");
#endif
            RawSaveData onDiskBeforeRetry{};
            {
                std::ifstream in(savePath, std::ios::binary);
                Check(in.is_open(), "issue8b previous valid save still exists");
                in.read(reinterpret_cast<char*>(&onDiskBeforeRetry), sizeof(onDiskBeforeRetry));
                Check(in.gcount() == static_cast<std::streamsize>(sizeof(onDiskBeforeRetry)), "issue8b previous valid save not truncated");
            }
            Check(onDiskBeforeRetry.Credits == 500, "issue8b atomic write preserved previous valid 500 on failure");

            // Next periodic flush persists offline snapshot 999 and clears queue.
            StorageFlushAllDirty();
            Check(StoragePendingSaveCount() == 0, "issue8b offline snapshot persisted and cleared on retry");

            StorageClientPutinServerHandle(player);
            auto* reloaded = GetPlayerStorageItem(player);
            Check(reloaded != nullptr && reloaded->GetCredits() == 999, "issue8b reloaded persisted 999 after offline retry");
            StorageClientDisconnectHandle(player);
        }
        else
        {
            StorageClientDisconnectHandle(player);
        }
    }

    // 3. Final flush failure on map end retains offline snapshot and reconnect before recovery inherits latest data
    {
        const std::string           steamId  = "STEAM_0_1_1008C";
        const std::filesystem::path savePath = storeDir / steamId;
        std::error_code             ec;
        std::filesystem::remove_all(savePath, ec);

        edict_t* player = SetupPlayer(2, "BobMapEnd", steamId);
        StorageClientPutinServerHandle(player);
        auto* storage = GetPlayerStorageItem(player);
        Check(storage != nullptr, "issue8c player loaded");

        std::filesystem::remove(savePath, ec);
        std::filesystem::create_directory(savePath, ec);

        storage->SetCredits(12345);
        StorageMapEndHandle();
        Check(GetPlayerStorageItem(player) == nullptr, "issue8c map end cleared online map");
        Check(StoragePendingSaveCount() == 1, "issue8c map end retained pending snapshot on flush failure");

        // Player reconnects while storage is still blocked -> must inherit 12345 and stay dirty.
        StorageClientPutinServerHandle(player);
        auto* reconnected = GetPlayerStorageItem(player);
        Check(reconnected != nullptr && reconnected->GetCredits() == 12345, "issue8c reconnect inherited pending snapshot credits");
        Check(reconnected->IsDirty(), "issue8c reconnected item remains dirty while disk still blocked");

        // Unblock disk and flush cleanly.
        std::filesystem::remove_all(savePath, ec);
        StorageFlushAllDirty();
        Check(!reconnected->IsDirty() && StoragePendingSaveCount() == 0, "issue8c flushed cleanly after disk recovered");
        StorageClientDisconnectHandle(player);
    }
}

// Issue #9: admin downgrade and language change survive map change
void TestIssue9AdminAndLangPersistOnMapChange(const std::filesystem::path& storeDir)
{
    GetEccoConfig()->StorePlayerScore = 2;
    GetEccoConfig()->SaveDelayTime    = 30.0f;
    GetEccoConfig()->PlayerStartScore = 50;
    GetEccoConfig()->DefaultLang      = "english";

    const std::string           steamId  = "STEAM_0_1_1009";
    const std::filesystem::path savePath = storeDir / steamId;
    std::error_code             ec;
    std::filesystem::remove_all(savePath, ec);

    edict_t* player = SetupPlayer(3, "Carol", steamId);
    StorageClientPutinServerHandle(player);
    auto* item = GetPlayerStorageItem(player);
    Check(item != nullptr, "issue9 player loaded");
    item->SetAdminLevel(ADMIN_LEVEL::OWNER);
    item->SetLang("english");
    item->FlushData();
    Check(!item->IsDirty(), "issue9 baseline save is clean");

    // Case A: clean player is only downgraded in admin level, then map changes
    item->SetAdminLevel(ADMIN_LEVEL::NONE);
    Check(item->IsDirty(), "issue9 SetAdminLevel marks dirty");
    StorageMapEndHandle();

    StorageClientPutinServerHandle(player);
    item = GetPlayerStorageItem(player);
    Check(item != nullptr && item->GetAdminLevel() == ADMIN_LEVEL::NONE, "issue9 admin downgrade persisted across map change");
    Check(!item->IsDirty(), "issue9 reloaded item is clean");

    // Case B: clean player only changes language, then map changes
    item->SetLang("schinese");
    Check(item->IsDirty(), "issue9 SetLang marks dirty");
    StorageMapEndHandle();

    StorageClientPutinServerHandle(player);
    item = GetPlayerStorageItem(player);
    Check(item != nullptr && std::strcmp(item->GetLang(), "schinese") == 0, "issue9 language change persisted across map change");
    StorageClientDisconnectHandle(player);
}

// Issue #10: mutating hooks during dispatch (self-remove, append, nested dispatch)
namespace Issue10Hooks
{
std::vector<std::string> g_trace;
int                      g_nestedRemaining = 0;

void HookB(IPlayerStorageItem*, int, int&)
{
    g_trace.push_back("B");
}

void HookC(IPlayerStorageItem*, int, int&)
{
    g_trace.push_back("C");
}

void HookA_SelfRemoveAndAppend(IPlayerStorageItem* player, int oldCredits, int& credits)
{
    g_trace.push_back("A");
    RemoveHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&HookA_SelfRemoveAndAppend));
    // Push multiple hooks to force potential vector reallocation if applied eagerly.
    AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&HookC));
    if (g_nestedRemaining > 0)
    {
        --g_nestedRemaining;
        int nestedCredits = credits;
        Call_OnPlayerCreditsChanged(player, oldCredits, nestedCredits);
    }
}

void ScoreHookB(IPlayerStorageItem*, int, int& added)
{
    g_trace.push_back("SB");
    added += 1;
}

void ScoreHookA(IPlayerStorageItem*, int, int& added)
{
    g_trace.push_back("SA");
    RemoveHook(Hook_Type::ON_PLAYER_SCORE_TO_CREDITS, reinterpret_cast<void*>(&ScoreHookA));
    AddHook(Hook_Type::ON_PLAYER_SCORE_TO_CREDITS, reinterpret_cast<void*>(&ScoreHookB));
    added += 10;
}

void MenuHookB(IEccoBaseExcutor*, IPlayerStorageItem*)
{
    g_trace.push_back("MB");
}

void MenuHookA(IEccoBaseExcutor*, IPlayerStorageItem*)
{
    g_trace.push_back("MA");
    RemoveHook(Hook_Type::ON_MENU_EXCUTE, reinterpret_cast<void*>(&MenuHookA));
    AddHook(Hook_Type::ON_MENU_EXCUTE, reinterpret_cast<void*>(&MenuHookB));
}
} // namespace Issue10Hooks

void TestIssue10HookMutationDuringDispatch()
{
    using namespace Issue10Hooks;

    // 1. Credits hook: self-remove + append + nested dispatch
    g_trace.clear();
    g_nestedRemaining = 1;
    AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&HookA_SelfRemoveAndAppend));
    AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&HookB));

    int credits = 100;
    Call_OnPlayerCreditsChanged(nullptr, 0, credits);
    // Outermost dispatch sees snapshot [A, B]; nested dispatch inside A also sees [A, B].
    // Pending ops (Remove A, Add C, Remove A, Add C) are applied after outermost finishes -> [B, C, C].
    const std::vector<std::string> expectedRound1 = {"A", "A", "B", "B"};
    Check(g_trace == expectedRound1, "issue10 round1 credits dispatch follows deferred snapshot semantics");

    g_trace.clear();
    Call_OnPlayerCreditsChanged(nullptr, 0, credits);
    const std::vector<std::string> expectedRound2 = {"B", "C", "C"};
    Check(g_trace == expectedRound2, "issue10 round2 reflects deferred remove and append");

    RemoveHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&HookB));
    RemoveHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&HookC));

    // 2. ScoreToCredits hook
    g_trace.clear();
    AddHook(Hook_Type::ON_PLAYER_SCORE_TO_CREDITS, reinterpret_cast<void*>(&ScoreHookA));
    int added = 0;
    Call_OnPlayerScoreToCredits(nullptr, 5, added);
    Check(g_trace == std::vector<std::string>{"SA"} && added == 10, "issue10 score hook round1");
    g_trace.clear();
    Call_OnPlayerScoreToCredits(nullptr, 6, added);
    Check(g_trace == std::vector<std::string>{"SB"} && added == 11, "issue10 score hook round2");
    RemoveHook(Hook_Type::ON_PLAYER_SCORE_TO_CREDITS, reinterpret_cast<void*>(&ScoreHookB));

    // 3. MenuExcuted hook
    g_trace.clear();
    AddHook(Hook_Type::ON_MENU_EXCUTE, reinterpret_cast<void*>(&MenuHookA));
    Call_OnMenuExcuted(nullptr, nullptr);
    Check(g_trace == std::vector<std::string>{"MA"}, "issue10 menu hook round1");
    g_trace.clear();
    Call_OnMenuExcuted(nullptr, nullptr);
    Check(g_trace == std::vector<std::string>{"MB"}, "issue10 menu hook round2");
    RemoveHook(Hook_Type::ON_MENU_EXCUTE, reinterpret_cast<void*>(&MenuHookB));
}

// Issue #11: corrupted save records do not read past fixed string buffers or trust bogus fields
void TestIssue11CorruptedSaveValidation(const std::filesystem::path& storeDir)
{
    GetEccoConfig()->StorePlayerScore = 2;
    GetEccoConfig()->SaveDelayTime    = 30.0f;
    GetEccoConfig()->PlayerStartScore = 42;
    GetEccoConfig()->DefaultLang      = "english";

    // 1. Valid legacy save still loads cleanly
    {
        const std::string steamId = "STEAM_0_1_1101";
        RawSaveData       valid{};
        std::strncpy(valid.SteamId, steamId.c_str(), sizeof(valid.SteamId) - 1);
        valid.Credits = 1234;
        std::strncpy(valid.Lang, "schinese", sizeof(valid.Lang) - 1);
        valid.Admin = static_cast<short>(ADMIN_LEVEL::ADMIN);
        valid.Flags = static_cast<unsigned long long>(STORAGE_FLAGS::NONE);
        WriteRawBytes(storeDir / steamId, &valid, sizeof(valid));

        edict_t* player = SetupPlayer(4, "Valid", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue11 valid save loaded");
        Check(item->GetCredits() == 1234, "issue11 valid credits preserved");
        Check(std::strcmp(item->GetLang(), "schinese") == 0, "issue11 valid lang preserved");
        Check(item->GetAdminLevel() == ADMIN_LEVEL::ADMIN, "issue11 valid admin preserved");
        StorageClientDisconnectHandle(player);
    }

    // 2. Truncated save falls back to safe defaults
    {
        const std::string steamId = "STEAM_0_1_1102";
        RawSaveData       partial{};
        std::strncpy(partial.SteamId, steamId.c_str(), sizeof(partial.SteamId) - 1);
        partial.Credits = 99999;
        partial.Admin   = static_cast<short>(ADMIN_LEVEL::OWNER);
        WriteRawBytes(storeDir / steamId, &partial, sizeof(partial) - 8);

        edict_t* player = SetupPlayer(5, "Truncated", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue11 truncated save fallback created");
        Check(item->GetCredits() == 42, "issue11 truncated credits reset to startScore");
        Check(item->GetAdminLevel() == ADMIN_LEVEL::NONE, "issue11 truncated admin reset to NONE");
        Check(std::strcmp(item->GetLang(), "") == 0, "issue11 truncated lang reset to empty");
        StorageClientDisconnectHandle(player);
    }

    // 3. Unterminated Lang string (all non-NUL bytes) must be rejected and not read out of bounds
    {
        const std::string steamId = "STEAM_0_1_1103";
        RawSaveData       unterm{};
        std::strncpy(unterm.SteamId, steamId.c_str(), sizeof(unterm.SteamId) - 1);
        unterm.Credits = 88888;
        std::memset(unterm.Lang, 'X', sizeof(unterm.Lang));
        unterm.Admin = static_cast<short>(ADMIN_LEVEL::OWNER);
        unterm.Flags = 0;
        WriteRawBytes(storeDir / steamId, &unterm, sizeof(unterm));

        edict_t* player = SetupPlayer(6, "UntermLang", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue11 unterminated lang fallback created");
        Check(item->GetCredits() == 42, "issue11 unterminated lang rejects bogus credits");
        Check(item->GetAdminLevel() == ADMIN_LEVEL::NONE, "issue11 unterminated lang rejects bogus admin");
        Check(std::strlen(item->GetLang()) == 0, "issue11 unterminated lang safely terminated");
        Check(GetTranslation(player, "hello") == "HelloEN", "issue11 GetTranslation falls back safely");
        StorageClientDisconnectHandle(player);
    }

    // 4. Out-of-range Admin level rejected
    {
        const std::string steamId = "STEAM_0_1_1104";
        RawSaveData       badAdmin{};
        std::strncpy(badAdmin.SteamId, steamId.c_str(), sizeof(badAdmin.SteamId) - 1);
        badAdmin.Credits = 5555;
        std::strncpy(badAdmin.Lang, "english", sizeof(badAdmin.Lang) - 1);
        badAdmin.Admin = 99;
        badAdmin.Flags = 0;
        WriteRawBytes(storeDir / steamId, &badAdmin, sizeof(badAdmin));

        edict_t* player = SetupPlayer(7, "BadAdmin", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr && item->GetCredits() == 42 && item->GetAdminLevel() == ADMIN_LEVEL::NONE,
              "issue11 out-of-range admin rejected");
        StorageClientDisconnectHandle(player);
    }

    // 5. Unknown flags bits rejected
    {
        const std::string steamId = "STEAM_0_1_1105";
        RawSaveData       badFlags{};
        std::strncpy(badFlags.SteamId, steamId.c_str(), sizeof(badFlags.SteamId) - 1);
        badFlags.Credits = 6666;
        std::strncpy(badFlags.Lang, "english", sizeof(badFlags.Lang) - 1);
        badFlags.Admin = static_cast<short>(ADMIN_LEVEL::ADMIN);
        badFlags.Flags = (1ULL << 10);
        WriteRawBytes(storeDir / steamId, &badFlags, sizeof(badFlags));

        edict_t* player = SetupPlayer(8, "BadFlags", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr && item->GetCredits() == 42 && item->GetAdminLevel() == ADMIN_LEVEL::NONE,
              "issue11 unknown flags rejected");
        StorageClientDisconnectHandle(player);
    }

    // 6. Read I/O error (transient unreadable file) must NOT overwrite the valid save on disk
    //    and must restore the original credits/admin/lang once readable again.
    {
        const std::string           steamId  = "STEAM_0_1_1106";
        const std::filesystem::path savePath = storeDir / steamId;
        RawSaveData                 original{};
        std::strncpy(original.SteamId, steamId.c_str(), sizeof(original.SteamId) - 1);
        original.Credits = 4321;
        std::strncpy(original.Lang, "schinese", sizeof(original.Lang) - 1);
        original.Admin = static_cast<short>(ADMIN_LEVEL::OWNER);
        original.Flags = 0;
        WriteRawBytes(savePath, &original, sizeof(original));

#ifdef _WIN32
        HANDLE lockHandle = CreateFileW(savePath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Check(lockHandle != INVALID_HANDLE_VALUE, "issue11 acquired exclusive lock to force read I/O failure");
        const bool simulatedReadIoError = true;
#else
        const bool simulatedReadIoError = (geteuid() != 0);
        if (simulatedReadIoError)
            Check(::chmod(savePath.c_str(), 0000) == 0, "issue11 chmod 0000 to force read I/O failure");
#endif
        if (simulatedReadIoError)
        {
            edict_t* player = SetupPlayer(8, "IoBlocked", steamId);
            StorageClientPutinServerHandle(player);
            auto* item = GetPlayerStorageItem(player);
            Check(item != nullptr && item->HasPendingReadError(), "issue11 read I/O error entered pending-retry state");
            Check(!item->IsDirty(), "issue11 read I/O error does not mark default state dirty");

            // Even if SaveData or FlushData is called while unreadable, original file must not be overwritten.
            item->SaveData();
            StorageFlushAllDirty();
            Check(item->HasPendingReadError(), "issue11 remains protected while file unreadable");

            // Restore readability -> next flush retries ReadData and recovers original credits/admin/lang.
#ifdef _WIN32
            CloseHandle(lockHandle);
            lockHandle = INVALID_HANDLE_VALUE;
#else
            Check(::chmod(savePath.c_str(), 0644) == 0, "issue11 restored save file readable");
#endif
            StorageFlushAllDirty();
            Check(!item->HasPendingReadError(), "issue11 read retry succeeded after file became readable");
            Check(item->GetCredits() == 4321, "issue11 recovered original credits 4321");
            Check(item->GetAdminLevel() == ADMIN_LEVEL::OWNER, "issue11 recovered original admin OWNER");
            Check(std::strcmp(item->GetLang(), "schinese") == 0, "issue11 recovered original lang schinese");
            StorageClientDisconnectHandle(player);
        }
    }

    // Helper for locking an existing save file to trigger read I/O failure cleanly on Windows and non-root POSIX.
    struct ScopedReadBlocker
    {
        std::filesystem::path path;
        bool                  active = false;
#ifdef _WIN32
        HANDLE handle = INVALID_HANDLE_VALUE;
#endif
        explicit ScopedReadBlocker(const std::filesystem::path& p) : path(p)
        {
#ifdef _WIN32
            handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            Check(handle != INVALID_HANDLE_VALUE, "acquire exclusive lock for read I/O test");
            active = true;
#else
            if (geteuid() != 0)
            {
                Check(::chmod(path.c_str(), 0000) == 0, "chmod 0000 for read I/O test");
                active = true;
            }
#endif
        }
        void Release()
        {
            if (!active)
                return;
#ifdef _WIN32
            if (handle != INVALID_HANDLE_VALUE)
            {
                CloseHandle(handle);
                handle = INVALID_HANDLE_VALUE;
            }
#else
            Check(::chmod(path.c_str(), 0644) == 0, "restore file mode after read I/O test");
#endif
            active = false;
        }
        ~ScopedReadBlocker() { Release(); }
    };

    // 7. Revoking OWNER -> NONE (and explicit lang override) while read is pending must NOT be dropped
    //    even though temporary in-memory admin is already NONE.
    {
        const std::string           steamId  = "STEAM_0_1_1107";
        const std::filesystem::path savePath = storeDir / steamId;
        RawSaveData                 original{};
        std::strncpy(original.SteamId, steamId.c_str(), sizeof(original.SteamId) - 1);
        original.Credits = 7000;
        std::strncpy(original.Lang, "schinese", sizeof(original.Lang) - 1);
        original.Admin = static_cast<short>(ADMIN_LEVEL::OWNER);
        original.Flags = 0;
        WriteRawBytes(savePath, &original, sizeof(original));

        ScopedReadBlocker blocker(savePath);
        if (blocker.active)
        {
            edict_t* player = SetupPlayer(8, "RevokeDuringLock", steamId);
            StorageClientPutinServerHandle(player);
            auto* item = GetPlayerStorageItem(player);
            Check(item != nullptr && item->HasPendingReadError(), "issue11-7 read blocked");
            Check(item->GetAdminLevel() == ADMIN_LEVEL::NONE, "issue11-7 temp in-memory admin starts NONE");

            // Explicit revocation to NONE + explicit language change to english while locked.
            item->SetAdminLevel(ADMIN_LEVEL::NONE);
            item->SetLang("english");
            Check(item->HasPendingMergeChanges(), "issue11-7 explicit revocation recorded despite matching temp NONE");

            blocker.Release();
            StorageFlushAllDirty();
            Check(!item->HasPendingReadError(), "issue11-7 recovered after unlock");
            Check(item->GetCredits() == 7000, "issue11-7 preserved original credits 7000");
            Check(item->GetAdminLevel() == ADMIN_LEVEL::NONE, "issue11-7 revoked OWNER stays NONE after recovery");
            Check(std::strcmp(item->GetLang(), "english") == 0, "issue11-7 explicit lang english overrides schinese");

            // Verify persisted on disk after disconnect and reload.
            StorageClientDisconnectHandle(player);
            StorageClientPutinServerHandle(player);
            auto* reloaded = GetPlayerStorageItem(player);
            Check(reloaded != nullptr && reloaded->GetAdminLevel() == ADMIN_LEVEL::NONE && reloaded->GetCredits() == 7000,
                  "issue11-7 revoked admin persisted on disk");
            StorageClientDisconnectHandle(player);
        }
    }

    // 8. Disconnect and map-end before read recovery must preserve pending merge ops (and compose across reconnect).
    {
        // 8a: Disconnect before unlock -> unlock -> periodic flush merges into original save
        const std::string           steamIdA  = "STEAM_0_1_1108A";
        const std::filesystem::path savePathA = storeDir / steamIdA;
        RawSaveData                 origA{};
        std::strncpy(origA.SteamId, steamIdA.c_str(), sizeof(origA.SteamId) - 1);
        origA.Credits = 5000;
        std::strncpy(origA.Lang, "schinese", sizeof(origA.Lang) - 1);
        origA.Admin = static_cast<short>(ADMIN_LEVEL::OWNER);
        origA.Flags = 0;
        WriteRawBytes(savePathA, &origA, sizeof(origA));

        ScopedReadBlocker blockerA(savePathA);
        if (blockerA.active)
        {
            edict_t* player = SetupPlayer(8, "DiscPendingMerge", steamIdA);
            StorageClientPutinServerHandle(player);
            auto* item = GetPlayerStorageItem(player);
            Check(item != nullptr && item->HasPendingReadError(), "issue11-8a read blocked");

            item->AddCredits(250);
            item->SetAdminLevel(ADMIN_LEVEL::NONE);
            StorageClientDisconnectHandle(player);
            Check(GetPlayerStorageItem(player) == nullptr, "issue11-8a online item freed");
            Check(StoragePendingSaveCount() == 1, "issue11-8a pending merge ops queued across disconnect");

            // Unlock and flush while player is offline -> merges into original save (5000 + 250 = 5250, NONE).
            blockerA.Release();
            StorageFlushAllDirty();
            Check(StoragePendingSaveCount() == 0, "issue11-8a pending merge flushed cleanly once unlocked");

            StorageClientPutinServerHandle(player);
            auto* reloaded = GetPlayerStorageItem(player);
            Check(reloaded != nullptr && reloaded->GetCredits() == 5250 && reloaded->GetAdminLevel() == ADMIN_LEVEL::NONE,
                  "issue11-8a reconnect loads merged credits 5250 and revoked admin");
            StorageClientDisconnectHandle(player);
        }

        // 8b: Map end while locked -> reconnect while still locked -> additional op -> unlock -> merged result
        const std::string           steamIdB  = "STEAM_0_1_1108B";
        const std::filesystem::path savePathB = storeDir / steamIdB;
        RawSaveData                 origB{};
        std::strncpy(origB.SteamId, steamIdB.c_str(), sizeof(origB.SteamId) - 1);
        origB.Credits = 5000;
        std::strncpy(origB.Lang, "english", sizeof(origB.Lang) - 1);
        origB.Admin = static_cast<short>(ADMIN_LEVEL::ADMIN);
        origB.Flags = 0;
        WriteRawBytes(savePathB, &origB, sizeof(origB));

        ScopedReadBlocker blockerB(savePathB);
        if (blockerB.active)
        {
            edict_t* player = SetupPlayer(8, "MapEndPendingMerge", steamIdB);
            StorageClientPutinServerHandle(player);
            auto* item = GetPlayerStorageItem(player);
            Check(item != nullptr && item->HasPendingReadError(), "issue11-8b read blocked");

            item->AddCredits(250);
            StorageMapEndHandle();
            Check(StoragePendingSaveCount() == 1, "issue11-8b map end kept pending merge ops");

            // Reconnect before unlock -> inherits pending ops, adds +100 more.
            StorageClientPutinServerHandle(player);
            auto* reconnected = GetPlayerStorageItem(player);
            Check(reconnected != nullptr && reconnected->HasPendingReadError(), "issue11-8b still blocked on reconnect");
            reconnected->AddCredits(100);

            blockerB.Release();
            StorageFlushAllDirty();
            Check(!reconnected->HasPendingReadError() && StoragePendingSaveCount() == 0, "issue11-8b recovered cleanly");
            Check(reconnected->GetCredits() == 5350, "issue11-8b composed +250 and +100 onto original 5000 == 5350");
            StorageClientDisconnectHandle(player);
        }
    }

    // 9. Boundary-clamping round-trips during pending read (+10/-10 at +100M, -10/+10 at -100M, and mid-range)
    {
        struct BoundaryCase
        {
            const char* steamId;
            int         initialCredits;
            int         firstDelta;
            int         secondDelta;
            int         expectedCredits;
            bool        splitAcrossDisconnect;
        };
        const BoundaryCase cases[] = {
            {"STEAM_0_1_1109A", 100000000, +10, -10, 99999990, false},
            {"STEAM_0_1_1109B", -100000000, -10, +10, -99999990, false},
            {"STEAM_0_1_1109C", 50000000, +10, -10, 50000000, false},
            {"STEAM_0_1_1109D", 100000000, +10, -10, 99999990, true},
            {"STEAM_0_1_1109E", -100000000, -10, +10, -99999990, true},
        };

        for (const auto& tc : cases)
        {
            const std::filesystem::path savePath = storeDir / tc.steamId;
            RawSaveData                 orig{};
            std::strncpy(orig.SteamId, tc.steamId, sizeof(orig.SteamId) - 1);
            orig.Credits = tc.initialCredits;
            std::strncpy(orig.Lang, "english", sizeof(orig.Lang) - 1);
            orig.Admin = static_cast<short>(ADMIN_LEVEL::NONE);
            orig.Flags = 0;
            WriteRawBytes(savePath, &orig, sizeof(orig));

            ScopedReadBlocker blocker(savePath);
            if (!blocker.active)
                continue;

            edict_t* player = SetupPlayer(8, "ClampRoundTrip", tc.steamId);
            StorageClientPutinServerHandle(player);
            auto* item = GetPlayerStorageItem(player);
            Check(item != nullptr && item->HasPendingReadError(), "issue11-9 read blocked");

            item->AddCredits(tc.firstDelta);
            if (tc.splitAcrossDisconnect)
            {
                StorageClientDisconnectHandle(player);
                StorageClientPutinServerHandle(player);
                item = GetPlayerStorageItem(player);
                Check(item != nullptr && item->HasPendingReadError(), "issue11-9 still blocked after reconnect");
            }
            item->AddCredits(tc.secondDelta);

            blocker.Release();
            StorageFlushAllDirty();
            Check(!item->HasPendingReadError(), "issue11-9 recovered after unlock");
            Check(item->GetCredits() == tc.expectedCredits, "issue11-9 sequential per-op clamping preserved across deferred merge");
            StorageClientDisconnectHandle(player);
        }
    }

    // 10. Switching Path.Data while an offline snapshot is queued yields identical reconnect semantics
    //     regardless of whether the old directory is writable or still blocked at reconnect time.
    {
        const std::string           savedDataDir = GetEccoConfig()->Path.Data;
        const std::filesystem::path altStoreDir  = storeDir.parent_path() / "store_alt";
        std::error_code             ec;
        std::filesystem::remove_all(altStoreDir, ec);
        std::filesystem::create_directories(altStoreDir, ec);

        for (int oldWritableOnReconnect = 0; oldWritableOnReconnect < 2; ++oldWritableOnReconnect)
        {
            const std::string           steamId     = oldWritableOnReconnect ? "STEAM_0_1_1110W" : "STEAM_0_1_1110B";
            const std::filesystem::path oldSavePath = storeDir / steamId;
            const std::filesystem::path newSavePath = altStoreDir / steamId;
            std::filesystem::remove_all(oldSavePath, ec);
            std::filesystem::remove_all(newSavePath, ec);

            GetEccoConfig()->Path.Data        = savedDataDir;
            GetEccoConfig()->PlayerStartScore = 42;

            edict_t* player = SetupPlayer(8, "PathSwitch", steamId);
            StorageClientPutinServerHandle(player);
            auto* item = GetPlayerStorageItem(player);
            Check(item != nullptr, "issue11-10 created in old dir");

            // Block old path and disconnect so an offline snapshot (8888) is queued for oldSavePath.
            std::filesystem::remove(oldSavePath, ec);
            std::filesystem::create_directory(oldSavePath, ec);
            item->SetCredits(8888);
            StorageClientDisconnectHandle(player);
            Check(StoragePendingSaveCount() == 1, "issue11-10 old-dir snapshot queued");

            if (oldWritableOnReconnect)
            {
                std::filesystem::remove_all(oldSavePath, ec);
            }

            // Switch Path.Data to store_alt and reconnect.
            GetEccoConfig()->Path.Data = "store_alt";
            StorageClientPutinServerHandle(player);
            auto* reconnected = GetPlayerStorageItem(player);
            Check(reconnected != nullptr && reconnected->GetCredits() == 42,
                  "issue11-10 reconnect in new Path.Data never leaks old-dir snapshot regardless of old-dir writability");

            // Unblock old dir if needed and flush -> old-dir snapshot flushes exclusively to oldSavePath.
            std::filesystem::remove_all(oldSavePath, ec);
            StorageFlushAllDirty();
            Check(StoragePendingSaveCount() == 0, "issue11-10 old-dir snapshot flushed back to old dir");

            RawSaveData oldOnDisk{};
            {
                std::ifstream in(oldSavePath, std::ios::binary);
                Check(in.is_open(), "issue11-10 old-dir file written after recovery");
                in.read(reinterpret_cast<char*>(&oldOnDisk), sizeof(oldOnDisk));
                Check(in.gcount() == static_cast<std::streamsize>(sizeof(oldOnDisk)) && oldOnDisk.Credits == 8888,
                      "issue11-10 old-dir file contains 8888");
            }
            StorageClientDisconnectHandle(player);
        }

        GetEccoConfig()->Path.Data = savedDataDir;
        std::filesystem::remove_all(altStoreDir, ec);
    }
}

void TestDeferredRecovery(const std::filesystem::path& storeDir)
{
    auto*             config  = GetEccoConfig();
    const std::string steamId = "STEAM_0_1_recovery";
    const auto        path    = storeDir / steamId;
    auto*             player  = SetupPlayer(8, "Recovery", steamId);
    RawSaveData       original{};
    std::strncpy(original.SteamId, steamId.c_str(), sizeof(original.SteamId) - 1);
    original.Credits = 5000;
    auto block       = [&] {
        std::filesystem::remove(path);
        Check(std::filesystem::create_directory(path), "block save record");
        StorageClientPutinServerHandle(player);
        Check(GetPlayerStorageItem(player)->HasPendingReadError(), "read is pending");
    };
    auto restore = [&] {
        Check(std::filesystem::remove(path), "unblock save record");
        WriteRawBytes(path, &original, sizeof(original));
    };
    static std::vector<int> oldBalances;
    auto                    hook = +[](IPlayerStorageItem* item, int old, int& target) {
        Check(item->GetPlayer() && GetPlayerStorageItem(item->GetPlayer()) == item && item->GetCredits() == old, "hook sees live player and actual balance");
        oldBalances.push_back(old);
        target += old / 1000;
    };
    config->StorePlayerScore = 2;
    for (bool reconnect : {false, true})
    {
        struct FrameAbort
        {};
        static bool abortSecondChange;
        static int  replayCalls;
        const auto  abortingHook = +[](IPlayerStorageItem* item, int, int&) {
            if (++replayCalls == 2 && abortSecondChange)
            {
                item->SetAdminLevel(ADMIN_LEVEL::OWNER);
                item->SaveData();
                throw FrameAbort{};
            }
        };

        block();
        AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(abortingHook));
        auto* item = GetPlayerStorageItem(player);
        item->AddCredits(10);
        item->AddCredits(20);
        const int provisionalCredits = item->GetCredits();
        if (reconnect)
            StorageClientDisconnectHandle(player);
        restore();
        abortSecondChange     = true;
        replayCalls           = 0;
        bool caughtFrameAbort = false;
        try
        {
            if (reconnect)
                StorageClientPutinServerHandle(player);
            else
                StorageFlushAllDirty();
        }
        catch (const FrameAbort&)
        {
            caughtFrameAbort = true;
        }
        item = GetPlayerStorageItem(player);
        Check(caughtFrameAbort && item && item->HasPendingReadError(), "aborted replay keeps the pending read state");
        Check(item->GetCredits() == (reconnect ? original.Credits : provisionalCredits) && item->GetAdminLevel() == ADMIN_LEVEL::NONE,
              "aborted replay restores the live record");
        RawSaveData onDisk{};
        {
            std::ifstream input(path, std::ios::binary);
            input.read(reinterpret_cast<char*>(&onDisk), sizeof(onDisk));
            Check(input.good() && onDisk.Credits == original.Credits && onDisk.Admin == original.Admin,
                  "reentrant save did not persist a partial replay");
        }
        abortSecondChange = false;
        replayCalls       = 0;
        StorageFlushAllDirty();
        Check(!item->HasPendingReadError() && replayCalls == 2 && item->GetCredits() == original.Credits + 30,
              "next flush retries the complete batch from the disk balance");
        RemoveHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(abortingHook));
        StorageClientDisconnectHandle(player);
    }
    for (bool reconnect : {false, true})
    {
        block();
        oldBalances.clear();
        AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(hook));
        GetPlayerStorageItem(player)->AddCredits(10);
        GetPlayerStorageItem(player)->AddCredits(20);
        Check(oldBalances.empty(), "hook waits for real balance");
        if (reconnect)
            StorageClientDisconnectHandle(player);
        restore();
        StorageFlushAllDirty();
        if (reconnect)
            StorageClientPutinServerHandle(player);
        Check(oldBalances == std::vector<int>{5000, 5015}, "hook runs once per transaction in order");
        Check(GetPlayerStorageItem(player)->GetCredits() == 5040, "hook preserves original balance");
        RemoveHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(hook));
        StorageClientDisconnectHandle(player);
    }
    config->StorePlayerScore = 0;
    for (int timing = 0; timing < 3; ++timing)
    {
        block();
        GetPlayerStorageItem(player)->AddCredits(100);
        StorageClientDisconnectHandle(player);
        if (timing == 2)
            StorageClientPutinServerHandle(player);
        restore();
        if (timing == 0)
            StorageFlushAllDirty();
        if (timing != 2)
            StorageClientPutinServerHandle(player);
        GetPlayerStorageItem(player)->AddCredits(7);
        StorageFlushAllDirty();
        Check(GetPlayerStorageItem(player)->GetCredits() == config->PlayerStartScore + 7, "reset once at reconnect before new earnings");
        StorageClientDisconnectHandle(player);
    }
    block();
    StorageMapEndHandle();
    Check(StoragePendingSaveCount() == 1, "flag-only policy change queued at map end");
    restore();
    StorageFlushAllDirty();
    RawSaveData   saved{};
    std::ifstream input(path, std::ios::binary);
    input.read(reinterpret_cast<char*>(&saved), sizeof(saved));
    Check(input.good() && saved.Flags == static_cast<unsigned long long>(STORAGE_FLAGS::DELETE_WHEN_DISCONNECT), "flag-only change persisted");
    input.close();
    config->StorePlayerScore = 2;
    StorageClientPutinServerHandle(player);
    GetPlayerStorageItem(player)->SetCredits(7000);
    std::filesystem::remove(path);
    std::filesystem::create_directory(path);
    StorageClientDisconnectHandle(player);
    restore();
    const auto oldDir = config->Path.Data;
    config->Path.Data += "/.";
    StorageClientPutinServerHandle(player);
    Check(GetPlayerStorageItem(player)->GetCredits() == 7000, "equivalent path inherits queued snapshot");
    GetPlayerStorageItem(player)->AddCredits(1);
    StorageFlushAllDirty();
    StorageClientDisconnectHandle(player);
    config->Path.Data = oldDir;
    StorageClientPutinServerHandle(player);
    Check(GetPlayerStorageItem(player)->GetCredits() == 7001, "old snapshot cannot overwrite newer write");
    StorageClientDisconnectHandle(player);
}

// Issue #12: clamp credits to [-100000000, 100000000], prevent overflow, and verify ScoreToCredits paths
namespace Issue12Hooks
{
int  g_overrideCredits = 0;
void OverrideCreditsHook(IPlayerStorageItem*, int, int& credits)
{
    credits = g_overrideCredits;
}
} // namespace Issue12Hooks

void TestIssue12CreditsClampingAndOverflow(const std::filesystem::path& storeDir)
{
    GetEccoConfig()->StorePlayerScore       = 2;
    GetEccoConfig()->SaveDelayTime          = 30.0f;
    GetEccoConfig()->PlayerStartScore       = 0;
    GetEccoConfig()->MoneyLimitePerMap      = -1;
    GetEccoConfig()->ScoreToMoneyMultiplier = 1.0f;

    // 1. Direct SetCredits and AddCredits boundaries + INT_MAX/INT_MIN deltas
    {
        const std::string steamId = "STEAM_0_1_1201";
        std::error_code   ec;
        std::filesystem::remove_all(storeDir / steamId, ec);

        edict_t* player = SetupPlayer(9, "Credits", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue12 item created");

        item->SetCredits(CPlayerStorageItem::kMaxCredits);
        Check(item->GetCredits() == 100000000, "issue12 exact max boundary");
        item->SetCredits(CPlayerStorageItem::kMinCredits);
        Check(item->GetCredits() == -100000000, "issue12 exact min boundary");
        item->SetCredits(100000001);
        Check(item->GetCredits() == 100000000, "issue12 SetCredits above max clamped");
        item->SetCredits(-100000001);
        Check(item->GetCredits() == -100000000, "issue12 SetCredits below min clamped");
        item->SetCredits(INT_MAX);
        Check(item->GetCredits() == 100000000, "issue12 SetCredits INT_MAX clamped");
        item->SetCredits(INT_MIN);
        Check(item->GetCredits() == -100000000, "issue12 SetCredits INT_MIN clamped");

        // AddCredits with overflow-inducing values
        item->SetCredits(90000000);
        item->AddCredits(20000000);
        Check(item->GetCredits() == 100000000, "issue12 AddCredits clamps upper overflow");
        item->AddCredits(INT_MAX);
        Check(item->GetCredits() == 100000000, "issue12 AddCredits INT_MAX at max stays clamped");
        item->AddCredits(INT_MIN);
        Check(item->GetCredits() == -100000000, "issue12 AddCredits INT_MIN from max clamps to min");
        item->AddCredits(INT_MIN);
        Check(item->GetCredits() == -100000000, "issue12 AddCredits INT_MIN at min stays clamped");
        item->AddCredits(INT_MAX);
        Check(item->GetCredits() == 100000000, "issue12 AddCredits INT_MAX from min clamps to max");
        item->SetCredits(-90000000);
        item->AddCredits(-20000000);
        Check(item->GetCredits() == -100000000, "issue12 AddCredits clamps lower overflow");

        // Hook-modified credits also clamped
        AddHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&Issue12Hooks::OverrideCreditsHook));
        Issue12Hooks::g_overrideCredits = 500000000;
        item->SetCredits(10);
        Check(item->GetCredits() == 100000000, "issue12 hook override above max clamped");
        Issue12Hooks::g_overrideCredits = INT_MIN;
        item->AddCredits(5);
        Check(item->GetCredits() == -100000000, "issue12 hook override INT_MIN clamped");
        RemoveHook(Hook_Type::ON_PLAYER_CREDITS_CHANGED, reinterpret_cast<void*>(&Issue12Hooks::OverrideCreditsHook));

        StorageClientDisconnectHandle(player);
    }

    // 2. Legacy save with out-of-range credits is clamped upon load
    for (int testCase = 0; testCase < 2; ++testCase)
    {
        const std::string steamId = testCase == 0 ? "STEAM_0_1_1202" : "STEAM_0_1_1203";
        RawSaveData       legacy{};
        std::strncpy(legacy.SteamId, steamId.c_str(), sizeof(legacy.SteamId) - 1);
        legacy.Credits = testCase == 0 ? 250000000 : -250000000;
        std::strncpy(legacy.Lang, "english", sizeof(legacy.Lang) - 1);
        legacy.Admin = static_cast<short>(ADMIN_LEVEL::NONE);
        legacy.Flags = 0;
        WriteRawBytes(storeDir / steamId, &legacy, sizeof(legacy));

        edict_t* player = SetupPlayer(10 + testCase, "LegacyCredits", steamId);
        StorageClientPutinServerHandle(player);
        auto*     item     = GetPlayerStorageItem(player);
        const int expected = testCase == 0 ? 100000000 : -100000000;
        Check(item != nullptr && item->GetCredits() == expected, "issue12 legacy out-of-range credits clamped on load");
        StorageClientDisconnectHandle(player);
    }

    // 3. ScoreToCredits: cross-zero large conversion (-80M + 150M == +70M) without prematurely capping delta to 100M
    {
        const std::string steamId = "STEAM_0_1_1204";
        std::error_code   ec;
        std::filesystem::remove_all(storeDir / steamId, ec);

        GetEccoConfig()->MoneyLimitePerMap      = -1;
        GetEccoConfig()->ScoreToMoneyMultiplier = 1500000.0f;

        edict_t* player = SetupPlayer(9, "CrossZero", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue12 cross-zero item created");
        item->CleanLastCredits();
        item->SetCredits(-80000000);
        item->ScoreToCredits(100); // delta = +150,000,000 -> final = +70,000,000
        Check(item->GetCredits() == 70000000, "issue12 ScoreToCredits cross-zero +150M from -80M equals +70M");

        // Reverse cross-zero: +80M - 150M == -70M
        item->SetCredits(80000000);
        item->ScoreToCredits(0); // delta = -150,000,000 -> final = -70,000,000
        Check(item->GetCredits() == -70000000, "issue12 ScoreToCredits cross-zero -150M from +80M equals -70M");
        StorageClientDisconnectHandle(player);
    }

    // 4. ScoreToCredits: per-map limit of 200M survives earn -> spend -> earn cycle
    {
        const std::string steamId = "STEAM_0_1_1205";
        std::error_code   ec;
        std::filesystem::remove_all(storeDir / steamId, ec);

        GetEccoConfig()->MoneyLimitePerMap      = 200000000;
        GetEccoConfig()->ScoreToMoneyMultiplier = 1000000.0f;

        edict_t* player = SetupPlayer(9, "MapLimit200M", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue12 map limit item created");
        item->CleanLastCredits();
        item->SetCredits(0);

        item->ScoreToCredits(100); // earn 100M (cumulative 100M)
        Check(item->GetCredits() == 100000000 && item->m_iLastCredits == 100000000, "issue12 first 100M earned");
        item->AddCredits(-100000000); // spend 100M (balance 0, cumulative still 100M)
        Check(item->GetCredits() == 0, "issue12 spent 100M");
        item->ScoreToCredits(200); // earn another 100M (cumulative 200M == map limit)
        Check(item->GetCredits() == 100000000 && item->m_iLastCredits == 200000000, "issue12 second 100M reached 200M map limit");
        item->AddCredits(-50000000); // spend 50M (balance 50M)
        item->ScoreToCredits(250);   // further score must NOT convert past 200M map limit
        Check(item->GetCredits() == 50000000 && item->m_iLastCredits == 200000000, "issue12 stopped converting after 200M per-map limit");
        StorageClientDisconnectHandle(player);
    }

    // 5. ScoreToCredits: huge finite multiplier and non-finite multipliers do not trigger UB
    {
        const std::string steamId = "STEAM_0_1_1206";
        std::error_code   ec;
        std::filesystem::remove_all(storeDir / steamId, ec);

        GetEccoConfig()->MoneyLimitePerMap = -1;

        edict_t* player = SetupPlayer(9, "HugeMult", steamId);
        StorageClientPutinServerHandle(player);
        auto* item = GetPlayerStorageItem(player);
        Check(item != nullptr, "issue12 huge multiplier item created");
        item->CleanLastCredits();
        item->SetCredits(0);

        GetEccoConfig()->ScoreToMoneyMultiplier = 1e30f;
        item->ScoreToCredits(1);
        Check(item->GetCredits() == 100000000, "issue12 huge finite positive multiplier saturates cleanly to +100M");
        item->ScoreToCredits(0);
        Check(item->GetCredits() == -100000000, "issue12 huge finite negative score diff saturates cleanly to -100M");

        GetEccoConfig()->ScoreToMoneyMultiplier = std::numeric_limits<float>::infinity();
        item->ScoreToCredits(1);
        Check(item->GetCredits() == 100000000, "issue12 +inf multiplier saturates cleanly to +100M");

        GetEccoConfig()->ScoreToMoneyMultiplier = std::numeric_limits<float>::quiet_NaN();
        item->SetCredits(12345);
        item->ScoreToCredits(2);
        Check(item->GetCredits() == 12345, "issue12 NaN multiplier adds 0 without UB");

        GetEccoConfig()->ScoreToMoneyMultiplier = 1.0f;
        StorageClientDisconnectHandle(player);
    }
}

// Issue #14: paginated menus with 11, 12, 13, 18 items always have exit, prev and back properly wired
void VerifyPaginatedMenu(size_t count, bool asSubmenu)
{
    ResetAllMenus();
    for (auto* p : g_aryEccoScriptItems)
        delete p;
    g_aryEccoScriptItems.clear();

    for (size_t i = 0; i < count; ++i)
    {
        char buf[64];
        if (asSubmenu)
            std::snprintf(buf, sizeof(buf), "cat.item_%02zu", i);
        else
            std::snprintf(buf, sizeof(buf), "item_%02zu", i);
        auto* scriptItem        = new CEccoScriptItem("");
        scriptItem->m_szName    = buf;
        scriptItem->m_szId      = buf;
        scriptItem->m_iCost     = 10;
        scriptItem->m_iFlags    = 0;
        scriptItem->m_szScripts = "";
        g_aryEccoScriptItems.push_back(scriptItem);
    }

    ParseRootMenu();
    Check(g_pRootMenuExecutor != nullptr, "issue14 root menu parsed");

    CEccoTextMenuExecutor* startPage      = g_pRootMenuExecutor;
    CBaseEccoExecutor*     expectedParent = nullptr;
    if (asSubmenu)
    {
        auto* subMenu = dynamic_cast<CEccoTextMenuExecutor*>(g_pRootMenuExecutor->GetOption(0));
        Check(subMenu != nullptr, "issue14 submenu created");
        expectedParent = g_pRootMenuExecutor;
        startPage      = subMenu;
    }

    constexpr size_t       itemsPerPage  = MAX_ITEMS_PER_PAGE - 1; // 6
    const size_t           expectedPages = (count + itemsPerPage - 1) / itemsPerPage;
    CEccoTextMenuExecutor* current       = startPage;
    CEccoTextMenuExecutor* prevPage      = nullptr;
    size_t                 totalContent  = 0;

    for (size_t pageIdx = 0; pageIdx < expectedPages; ++pageIdx)
    {
        Check(current != nullptr, "issue14 page exists");
        Check(current->GetSize() == MAX_MENU_OPTIONS, "issue14 every page has 10 slots");

        const size_t expectedOnPage = (std::min)(itemsPerPage, count - pageIdx * itemsPerPage);
        for (size_t s = 0; s < itemsPerPage; ++s)
        {
            if (s < expectedOnPage)
            {
                Check(dynamic_cast<CEccoScriptExecutor*>(current->GetOption(s)) != nullptr, "issue14 content slot populated");
                ++totalContent;
            }
            else
            {
                Check(current->GetOption(s) == nullptr, "issue14 padding slot is null");
            }
        }

        // Slot 6: Back (nullptr for root, CEccoBackExecutor pointing to expectedParent for submenu)
        if (asSubmenu)
        {
            auto* back = dynamic_cast<CEccoBackExecutor*>(current->GetOption(6));
            Check(back != nullptr && back->m_szId == "ecco_menu_back" && back->m_pParentExecutor == expectedParent,
                  "issue14 submenu back points to parent menu");
        }
        else
        {
            Check(current->GetOption(6) == nullptr, "issue14 root menu back slot is null");
        }

        // Slot 7: Prev page
        if (pageIdx == 0)
        {
            Check(current->GetOption(7) == nullptr, "issue14 first page has no prev page");
        }
        else
        {
            auto* prev = dynamic_cast<CEccoBackExecutor*>(current->GetOption(7));
            Check(prev != nullptr && prev->m_szId == "ecco_menu_prev_page" && prev->m_pParentExecutor == prevPage,
                  "issue14 prev page points to previous page");
        }

        // Slot 9: Exit on EVERY page including full last page
        auto* exitOpt = current->GetOption(9);
        Check(exitOpt != nullptr && exitOpt->m_szId == "ecco_menu_exit", "issue14 page has exit option at slot 9");

        // Slot 8: Next page (non-null except last page)
        if (pageIdx + 1 < expectedPages)
        {
            auto* next = dynamic_cast<CEccoTextMenuExecutor*>(current->GetOption(8));
            Check(next != nullptr && next->m_szId == "ecco_menu_next_page", "issue14 non-last page has next page");
            prevPage = current;
            current  = next;
        }
        else
        {
            Check(current->GetOption(8) == nullptr, "issue14 last page has no next page");
        }
    }

    Check(totalContent == count, "issue14 all content items present");
    ResetAllMenus();
    for (auto* p : g_aryEccoScriptItems)
        delete p;
    g_aryEccoScriptItems.clear();
}

void TestIssue14PaginatedMenuExit()
{
    for (size_t count : {11u, 12u, 13u, 18u})
    {
        VerifyPaginatedMenu(count, false);
        VerifyPaginatedMenu(count, true);
    }
}

// Issue #15: translation hot-reload refreshes available language list
void TestIssue15TranslationHotReload(const std::filesystem::path& langDir)
{
    GetEccoConfig()->StorePlayerScore = 2;
    GetEccoConfig()->SaveDelayTime    = 30.0f;
    GetEccoConfig()->DefaultLang      = "english";

    // Prime cache with initial languages (english, schinese)
    const auto& initialLangs = GetAvaliableLangs();
    Check(std::find(initialLangs.begin(), initialLangs.end(), "english") != initialLangs.end(), "issue15 initial has english");
    Check(std::find(initialLangs.begin(), initialLangs.end(), "schinese") != initialLangs.end(), "issue15 initial has schinese");
    Check(std::find(initialLangs.begin(), initialLangs.end(), "french") == initialLangs.end(), "issue15 initial lacks french");

    // Add french.toml and remove schinese.toml, then hot-reload
    WriteTextFile(langDir / "french.toml", "[Lang]\nhello=\"BonjourFR\"\n");
    std::error_code ec;
    std::filesystem::remove(langDir / "schinese.toml", ec);

    ResetTranslations();
    LoadTranslations();

    const auto& reloadedLangs = GetAvaliableLangs();
    Check(std::find(reloadedLangs.begin(), reloadedLangs.end(), "english") != reloadedLangs.end(), "issue15 reloaded has english");
    Check(std::find(reloadedLangs.begin(), reloadedLangs.end(), "french") != reloadedLangs.end(), "issue15 reloaded has added french");
    Check(std::find(reloadedLangs.begin(), reloadedLangs.end(), "schinese") == reloadedLangs.end(), "issue15 reloaded drops removed schinese");

    // Verify player lang selection respects updated list
    edict_t* player = SetupPlayer(12, "Polyglot", "STEAM_0_1_1501");
    StorageClientPutinServerHandle(player);
    auto* item = GetPlayerStorageItem(player);
    Check(item != nullptr, "issue15 storage item created");
    item->SetLang("french");
    Check(std::strcmp(item->GetLang(), "french") == 0, "issue15 newly added lang selectable");
    Check(GetTranslation(player, "hello") == "BonjourFR", "issue15 newly added lang translation active");
    item->SetLang("schinese");
    Check(std::strcmp(item->GetLang(), "english") == 0, "issue15 removed lang rejected and falls back to default");
    StorageClientDisconnectHandle(player);
}
} // namespace

IEccoScriptSystem::Result EvalScriptContent(edict_t*, CEccoScriptExecutor*)
{
    ++g_evalCalls;
    return IEccoScriptSystem::Result::OK;
}

int main()
{
    std::error_code       ec;
    std::filesystem::path mockRoot = std::filesystem::temp_directory_path(ec) / "ecco-test-core-fixes";
    std::filesystem::remove_all(mockRoot, ec);
    const std::filesystem::path langDir  = mockRoot / "addons" / "ecco" / "lang";
    const std::filesystem::path storeDir = mockRoot / "addons" / "ecco" / "store";
    std::filesystem::create_directories(langDir, ec);
    std::filesystem::create_directories(storeDir, ec);
    Check(!ec, "create mock test directories");

    WriteTextFile(langDir / "english.toml", "[Lang]\nhello=\"HelloEN\"\n");
    WriteTextFile(langDir / "schinese.toml", "[Lang]\nhello=\"HelloCN\"\n");
    WriteTextFile(mockRoot / "addons" / "ecco" / "Config.toml",
                  "[Ecco]\nDefaultLang=\"english\"\nStorePlayerScore=2\nPlayerStartScore=0\nSaveDelayTime=30.0\n"
                  "[Ecco.Path]\nData=\"store\"\n"
                  "[Ecco.BuyMenu]\nKeepOpenTime=10.0\nReOpenMenuAfterBuy=false\n");

    InitMockEngine(mockRoot);
    Check(LoadEccoConfig(), "load mock Ecco config");
    LoadTranslations();

    TestIssue7MenuSelectInterception();
    TestIssue8FailedSaveRetainsDirty(storeDir);
    TestIssue9AdminAndLangPersistOnMapChange(storeDir);
    TestIssue10HookMutationDuringDispatch();
    TestIssue11CorruptedSaveValidation(storeDir);
    TestDeferredRecovery(storeDir);
    TestIssue12CreditsClampingAndOverflow(storeDir);
    TestIssue14PaginatedMenuExit();
    TestIssue15TranslationHotReload(langDir);

    ResetTranslations();
    std::filesystem::remove_all(mockRoot, ec);
    std::puts("Ecco core issue fixes (#7-#12, #14-#15) unit tests passed.");
    return 0;
}
