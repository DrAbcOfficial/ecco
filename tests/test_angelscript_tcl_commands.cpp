#include <extdll.h>
#include <meta_api.h>
#include <signatures_template.h>
#include <asext_api.h>

#include "angelscript/angelscript.hpp"
#include "api/EccoObjectGeneration.h"
#include "api/IEccoPlugin.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>

IMPORT_ASEXT_API_DEFINE()

IEccoFuncs*         g_pEccoFuncs             = nullptr;
IEccoScriptSystem*  g_pScriptSystem          = nullptr;
bool                g_bEccoAngelScriptActive = true;
enginefuncs_t       g_engfuncs{};
static globalvars_t s_globals{};
globalvars_t*       gpGlobals       = &s_globals;
meta_globals_t*     gpMetaGlobals   = nullptr;
gamedll_funcs_t*    gpGamedllFuncs  = nullptr;
mutil_funcs_t*      gpMetaUtilFuncs = nullptr;
plugin_info_t*      gpPlugin_info   = nullptr;

extern void     CleanASTCLFuncs();
extern "C" void SetEccoObjectGenerations(EccoPlayerStorageGeneration player, EccoMenuGeneration menu);

class IASEccoBaseExcutor;

namespace
{
void* g_menuHandleToTrack;
bool  g_menuHandleReleased;
} // namespace

void* operator new(std::size_t size)
{
    if (auto* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept
{
    if (memory && memory == g_menuHandleToTrack)
    {
        g_menuHandleReleased = true;
        g_menuHandleToTrack  = nullptr;
    }
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept { ::operator delete(memory); }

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

struct MockCString
{
    CString     raw{};
    std::string storage;

    explicit MockCString(const std::string& value) : storage(value)
    {
        raw.m_ptr      = storage.data();
        raw.m_len      = static_cast<unsigned int>(storage.size());
        raw.m_capacity = static_cast<unsigned int>(storage.capacity());
    }

    CString* ptr() { return &raw; }
};

class MockScriptFunction final : public asIScriptFunction
{
public:
    int addRefCount  = 0;
    int releaseCount = 0;
    int refCount     = 1;

    asIScriptEngine* GetEngine() const override { return nullptr; }
    int              AddRef() const override
    {
        auto* self = const_cast<MockScriptFunction*>(this);
        ++self->addRefCount;
        return ++self->refCount;
    }
    int Release() const override
    {
        auto* self = const_cast<MockScriptFunction*>(this);
        ++self->releaseCount;
        return --self->refCount;
    }
    int                GetId() const override { return 0; }
    asEFuncType        GetFuncType() const override { return asFUNC_SCRIPT; }
    const char*        GetModuleName() const override { return ""; }
    asIScriptModule*   GetModule() const override { return nullptr; }
    const char*        GetScriptSectionName() const override { return ""; }
    const char*        GetConfigGroup() const override { return ""; }
    asDWORD            GetAccessMask() const override { return 0; }
    void*              GetAuxiliary() const override { return nullptr; }
    asITypeInfo*       GetObjectType() const override { return nullptr; }
    const char*        GetObjectName() const override { return ""; }
    const char*        GetName() const override { return ""; }
    const char*        GetNamespace() const override { return ""; }
    const char*        GetDeclaration(bool, bool, bool) const override { return ""; }
    bool               IsReadOnly() const override { return false; }
    bool               IsPrivate() const override { return false; }
    bool               IsProtected() const override { return false; }
    bool               IsFinal() const override { return false; }
    bool               IsOverride() const override { return false; }
    bool               IsShared() const override { return false; }
    bool               IsExplicit() const override { return false; }
    bool               IsProperty() const override { return false; }
    asUINT             GetParamCount() const override { return 0; }
    int                GetParam(asUINT, int*, asDWORD*, const char**, const char**) const override { return 0; }
    int                GetReturnTypeId(asDWORD*) const override { return 0; }
    int                GetTypeId() const override { return 0; }
    bool               IsCompatibleWithTypeId(int) const override { return false; }
    void*              GetDelegateObject() const override { return nullptr; }
    asITypeInfo*       GetDelegateObjectType() const override { return nullptr; }
    asIScriptFunction* GetDelegateFunction() const override { return nullptr; }
    asUINT             GetVarCount() const override { return 0; }
    int                GetVar(asUINT, const char**, int*) const override { return 0; }
    const char*        GetVarDecl(asUINT, bool) const override { return ""; }
    int                FindNextLineWithCode(int) const override { return 0; }
    asDWORD*           GetByteCode(asUINT*) override { return nullptr; }
    void*              SetUserData(void*, asPWORD) override { return nullptr; }
    void*              GetUserData(asPWORD) const override { return nullptr; }
};

class MockScriptSystem final : public IEccoScriptSystem
{
public:
    struct Entry
    {
        std::string symbol;
        std::string description;
        void*       userArgs = nullptr;
    };

    std::map<std::string, Entry> commands;
    int                          createCalls = 0;
    int                          removeCalls = 0;

    void CreateCommand(const char* name, const char* symbol, const char* description, fnFunc, void* user_args) override
    {
        ++createCalls;
        commands[name] = Entry{symbol ? symbol : "", description ? description : "", user_args};
    }

    void RemoveCommand(const char* name) override
    {
        ++removeCalls;
        commands.erase(name);
    }

    Result      Eval(const char*) override { return Result::OK; }
    void        ThrowError(const char*, const char*) override {}
    Object*     NewObject() override { return nullptr; }
    Object*     NewIntObject(int) override { return nullptr; }
    Object*     NewStringObject(const char*, size_t) override { return nullptr; }
    Object*     NewDoubleObject(double) override { return nullptr; }
    Object*     NewDictObject() override { return nullptr; }
    void        SetDictValue(Object*, const char*, Object*) override {}
    Object*     GetDictValue(Object*, const char*) override { return nullptr; }
    Object*     NewBooleanObject(bool) override { return nullptr; }
    Object*     NewListObject(size_t, Object**) override { return nullptr; }
    Object*     GetListObject(Object*, size_t) override { return nullptr; }
    void        AppendListObject(Object*, Object*) override {}
    void        SetListObject(Object*, size_t, Object*) override {}
    size_t      GetListSize(Object*) override { return 0; }
    void        SetObjectResult(Object*) override {}
    void        SetValue(const char*, Object*) override {}
    void        UnsetValue(const char*) override {}
    Object*     GetValue(const char*) override { return nullptr; }
    int         GetValueInt(Object*) override { return 0; }
    const char* GetValueString(Object*, size_t*) override { return nullptr; }
    double      GetValueDouble(Object*) override { return 0.0; }
    float       GetValueFloat(Object*) override { return 0.0f; }
    bool        GetValueBoolean(Object*) override { return false; }
    void        ResetEnviroment() override {}
    void*       GetScriptEngine() const override { return nullptr; }
};

using RegisterTclFn   = void (*)(void*, CString*, CString*, CString*, aslScriptFunction*);
using UnregisterTclFn = void (*)(void*, CString*);

void*           g_eccoFuncsObj    = nullptr;
RegisterTclFn   g_registerTclFn   = nullptr;
UnregisterTclFn g_unregisterTclFn = nullptr;

bool MockRegisterDocInitCallback(fnASDocInitCallback cb)
{
    cb(nullptr);
    return true;
}
void MockRegisterObjectType(CASDocumentation*, const char*, const char*, int, unsigned int) {}
void MockRegisterObjectBehaviourEx(CASDocumentation*, const char*, const char*, int, const char*, void*, int) {}
void MockRegisterEnum(CASDocumentation*, const char*, const char*, int) {}
void MockRegisterEnumValue(CASDocumentation*, const char*, const char*, const char*, int) {}
void MockRegisterFuncDef(CASDocumentation*, const char*, const char*) {}

class MockMenu final : public IEccoBaseExcutor
{
public:
    void        Excute(edict_t*, int) override {}
    const char* GetDisplayNameRaw(edict_t*) override { return "test menu"; }
    const char* GetId() override { return "test_menu"; }
    size_t      GetIndex() override { return 1; }
    int         GetCost() const override { return 0; }
};

struct FrameAbort
{};

void ThrowFromMenuHook(void*, int argCount, ...)
{
    std::va_list args;
    va_start(args, argCount);
    g_menuHandleToTrack = va_arg(args, IASEccoBaseExcutor*);
    va_end(args);
    throw FrameAbort{};
}

void TestAbortedMenuHook()
{
    fnASEXT_CallHook callback = ThrowFromMenuHook;
    MockMenu         menu;
    SetEccoObjectGenerations(nullptr, +[](const IEccoBaseExcutor*) -> std::uint64_t { return 1; });
    g_AngelHook.MenuExcuted = &menu;
    ASEXT_CallHook          = &callback;
    bool caughtFrameAbort   = false;
    try
    {
        CallAngelScriptMenuHook(&menu, nullptr);
    }
    catch (const FrameAbort&)
    {
        caughtFrameAbort = true;
    }
    Check(caughtFrameAbort && g_menuHandleReleased, "frame abort propagates after releasing the menu hook handle");
    ASEXT_CallHook          = nullptr;
    g_AngelHook.MenuExcuted = nullptr;
    SetEccoObjectGenerations(nullptr, nullptr);
}

void MockRegisterGlobalProperty(CASDocumentation*, const char*, const char* decl, void* ptr)
{
    if (decl && std::strstr(decl, "g_EccoFuncs") != nullptr)
        g_eccoFuncsObj = ptr;
}

void MockRegisterObjectMethodEx(CASDocumentation*, const char*, const char* className, const char* decl, void* funcPtr, int)
{
    if (!className || std::strcmp(className, "CEccoFuncs") != 0 || !decl || !funcPtr)
        return;
    const auto* fp = static_cast<const asSFuncPtr*>(funcPtr);
    if (std::strstr(decl, "RegisterTCLFunction(") != nullptr)
        g_registerTclFn = reinterpret_cast<RegisterTclFn>(fp->ptr.f.func);
    else if (std::strstr(decl, "UnregisteTCLFunction(") != nullptr)
        g_unregisterTclFn = reinterpret_cast<UnregisterTclFn>(fp->ptr.f.func);
}
} // namespace

int main()
{
    MockScriptSystem mockScriptSys;
    g_pScriptSystem = &mockScriptSys;

    ASEXT_RegisterDocInitCallback   = MockRegisterDocInitCallback;
    ASEXT_RegisterObjectType        = MockRegisterObjectType;
    ASEXT_RegisterObjectBehaviourEx = MockRegisterObjectBehaviourEx;
    ASEXT_RegisterObjectMethodEx    = MockRegisterObjectMethodEx;
    ASEXT_RegisterEnum              = MockRegisterEnum;
    ASEXT_RegisterEnumValue         = MockRegisterEnumValue;
    ASEXT_RegisterFuncDef           = MockRegisterFuncDef;
    ASEXT_RegisterGlobalProperty    = MockRegisterGlobalProperty;

    Check(RegisterAngelScriptMethods(), "register AngelScript methods");
    Check(g_eccoFuncsObj && g_registerTclFn && g_unregisterTclFn, "captured RegisterTCLFunction and UnregisteTCLFunction bindings");
    TestAbortedMenuHook();

    MockCString args("int player, int menu");
    MockCString desc("long command test");

    // 1. 63-byte name: register & unregister by exact name
    {
        const std::string  name63(63, 'a');
        MockCString        cName63(name63);
        MockScriptFunction fn63;

        g_registerTclFn(g_eccoFuncsObj, cName63.ptr(), args.ptr(), desc.ptr(), reinterpret_cast<aslScriptFunction*>(&fn63));
        Check(mockScriptSys.commands.count(name63) == 1, "issue16 63-byte command registered without truncation");
        Check(fn63.refCount == 2, "issue16 63-byte command AddRef called");

        g_unregisterTclFn(g_eccoFuncsObj, cName63.ptr());
        Check(mockScriptSys.commands.count(name63) == 0, "issue16 63-byte command unregistered by exact name");
        Check(fn63.refCount == 1 && fn63.releaseCount == 1, "issue16 63-byte command Release called");
    }

    // 2. 64-byte name: register & unregister by exact name (no 63-byte truncation)
    {
        const std::string  name64(64, 'b');
        MockCString        cName64(name64);
        MockScriptFunction fn64;

        g_registerTclFn(g_eccoFuncsObj, cName64.ptr(), args.ptr(), desc.ptr(), reinterpret_cast<aslScriptFunction*>(&fn64));
        Check(mockScriptSys.commands.count(name64) == 1, "issue16 64-byte command registered with full name");
        Check(mockScriptSys.commands.count(name64.substr(0, 63)) == 0, "issue16 64-byte command is not truncated to 63 bytes");
        Check(fn64.refCount == 2, "issue16 64-byte command AddRef called");

        g_unregisterTclFn(g_eccoFuncsObj, cName64.ptr());
        Check(mockScriptSys.commands.count(name64) == 0, "issue16 64-byte command unregistered by original name");
        Check(fn64.refCount == 1 && fn64.releaseCount == 1, "issue16 64-byte command Release called");
    }

    // 3. Two distinct names sharing the same 63-byte prefix do not collide
    {
        const std::string  prefix63(63, 'p');
        const std::string  nameA = prefix63 + "_alpha_command";
        const std::string  nameB = prefix63 + "_beta_command";
        MockCString        cNameA(nameA);
        MockCString        cNameB(nameB);
        MockScriptFunction fnA;
        MockScriptFunction fnB;

        g_registerTclFn(g_eccoFuncsObj, cNameA.ptr(), args.ptr(), desc.ptr(), reinterpret_cast<aslScriptFunction*>(&fnA));
        g_registerTclFn(g_eccoFuncsObj, cNameB.ptr(), args.ptr(), desc.ptr(), reinterpret_cast<aslScriptFunction*>(&fnB));

        Check(mockScriptSys.commands.size() == 2, "issue16 two commands sharing 63-byte prefix coexist");
        Check(mockScriptSys.commands.count(nameA) == 1 && mockScriptSys.commands.at(nameA).userArgs == &fnA,
              "issue16 command A preserved intact");
        Check(mockScriptSys.commands.count(nameB) == 1 && mockScriptSys.commands.at(nameB).userArgs == &fnB,
              "issue16 command B preserved intact");
        Check(fnA.refCount == 2 && fnB.refCount == 2, "issue16 both script functions AddRef'd");

        g_unregisterTclFn(g_eccoFuncsObj, cNameA.ptr());
        Check(mockScriptSys.commands.count(nameA) == 0 && mockScriptSys.commands.count(nameB) == 1,
              "issue16 unregistering A removes only A");
        Check(fnA.refCount == 1 && fnA.releaseCount == 1 && fnB.refCount == 2,
              "issue16 unregistering A releases only fnA");

        g_unregisterTclFn(g_eccoFuncsObj, cNameB.ptr());
        Check(mockScriptSys.commands.empty(), "issue16 unregistering B removes B");
        Check(fnB.refCount == 1 && fnB.releaseCount == 1, "issue16 unregistering B releases fnB");
    }

    // 4. CleanASTCLFuncs releases any remaining long-named commands cleanly
    {
        const std::string  longName = std::string(80, 'z');
        MockCString        cLong(longName);
        MockScriptFunction fnLong;
        g_registerTclFn(g_eccoFuncsObj, cLong.ptr(), args.ptr(), desc.ptr(), reinterpret_cast<aslScriptFunction*>(&fnLong));
        Check(mockScriptSys.commands.count(longName) == 1 && fnLong.refCount == 2, "issue16 long command registered before cleanup");
        CleanASTCLFuncs();
        Check(mockScriptSys.commands.empty() && fnLong.refCount == 1 && fnLong.releaseCount == 1,
              "issue16 CleanASTCLFuncs removes and releases long command");
    }

    std::puts("Ecco AngelScript long Tcl command (#16) unit tests passed.");
    return 0;
}
