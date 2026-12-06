#include <format>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <sstream>
#include <algorithm>
#include <exception>

#include "tcl_dynamic.h"
#undef DLLEXPORT
#undef DLLIMPORT
#undef CRTIMPORT

#include "CEccoScriptSystem.h"

#include <extdll.h>
#include "meta_utility.h"

static Tcl_Interp* s_pTclinterp          = nullptr;
static bool        s_acceptingCommands   = false;
static char        s_szLibpath[MAX_PATH] = {0};
static char        s_szPkgpath[MAX_PATH] = {0};

namespace
{
struct TclEvaluationScope
{
    TclEvaluationScope() : previous(current)
    {
        if (!current)
            current = &exception;
    }
    ~TclEvaluationScope() { current = previous; }

    TclEvaluationScope(const TclEvaluationScope&)            = delete;
    TclEvaluationScope& operator=(const TclEvaluationScope&) = delete;

    static inline thread_local std::exception_ptr* current = nullptr;
    std::exception_ptr* const                      previous;
    std::exception_ptr                             exception;
};
} // namespace

struct CScriptCommandBinding;

class CScriptCmd
{
public:
    std::string                                   name;
    std::string                                   description;
    IEccoScriptSystem*                            interface;
    std::string                                   symbol;
    std::vector<IEccoScriptSystem::ScriptArgType> required_args;
    size_t                                        min_args = 0;
    std::string                                   args_str;
    IEccoScriptSystem::fnFunc                     callback;
    void*                                         user_args;
    CScriptCommandBinding*                        binding = nullptr;
};

struct CScriptCommandBinding
{
    std::shared_ptr<CScriptCmd> command;
    Tcl_Interp*                 interp;
    Tcl_Command                 token;
};

//以命令名内容为 key（不要用 const char* 裸指针做 key：指针比较会让
//RemoveCommand 无法按名命中，调用方传临时缓冲时 key 还会悬垂）
static std::map<std::string, std::shared_ptr<CScriptCmd>> s_mapCommands{};

static void BindScriptCommand(Tcl_Interp* interp, const std::shared_ptr<CScriptCmd>& cmd, Tcl_CmdProc* handler)
{
    auto binding   = std::make_unique<CScriptCommandBinding>(CScriptCommandBinding{cmd, interp, nullptr});
    binding->token = Tcl_CreateCommand(interp, cmd->name.c_str(), handler, binding.get(), [](ClientData data) {
        std::unique_ptr<CScriptCommandBinding> removed(static_cast<CScriptCommandBinding*>(data));
        if (removed->command->binding == removed.get())
            removed->command->binding = nullptr;
    });
    if (!binding->token)
        return;

    cmd->binding       = binding.release();
    const auto current = s_mapCommands.find(cmd->name);
    if (current == s_mapCommands.end() || current->second != cmd)
        Tcl_DeleteCommandFromToken(interp, cmd->binding->token);
}

std::vector<std::string> GetTCLCommandsDoc()
{
    std::vector<std::string> docs;
    std::string              buffer = std::format("|{:<24} | {:<36} | {:<48} ", "Command", "Args", "Description");
    docs.push_back(buffer);
    for (const auto& [name, cmd] : s_mapCommands)
    {
        buffer = std::format("|{:<24} | {:<36} | {:<48}", name, cmd->symbol, cmd->description);
        docs.push_back(buffer);
    }
    return docs;
}

CEccoScriptSystem::CEccoScriptSystem()
{
    if (s_pTclinterp)
        Tcl_DeleteInterp(s_pTclinterp);
    s_pTclinterp        = Tcl_CreateInterp();
    s_acceptingCommands = true;

    auto tclPath = std::filesystem::path(EccoMetaUtility::GetGameDir());
    tclPath /= "addons/ecco/tcl";
    auto libPath = tclPath / "lib";
    auto pkgPath = tclPath / EccoMetaUtility::GetArchSubdir() / "pkg";
    if (!std::filesystem::is_directory(pkgPath))
    {
        pkgPath = tclPath / "pkg";
    }
    //拷满 MAX_PATH 时 strncpy 不写终止符，与 Reset() 一样留一位手动补 0
    strncpy(s_szLibpath, libPath.generic_string().c_str(), sizeof(s_szLibpath) - 1);
    s_szLibpath[sizeof(s_szLibpath) - 1] = '\0';
    strncpy(s_szPkgpath, pkgPath.generic_string().c_str(), sizeof(s_szPkgpath) - 1);
    s_szPkgpath[sizeof(s_szPkgpath) - 1] = '\0';

    Tcl_SetVar(s_pTclinterp, "tcl_library", s_szLibpath, TCL_GLOBAL_ONLY);
    Tcl_SetVar(s_pTclinterp, "tcl_pkgPath", s_szPkgpath, TCL_GLOBAL_ONLY);
    Tcl_SetVar(s_pTclinterp, "tcl_interactive", "0", TCL_GLOBAL_ONLY);
    if (Tcl_Init(s_pTclinterp) == TCL_ERROR)
    {
        LOG_ERROR(PLID, "Tcl init failed!\n%s", Tcl_GetStringResult(s_pTclinterp));
        return;
    }
#define MAX_AUTO_PATH (MAX_PATH * 2 + 6)
    char path[MAX_AUTO_PATH];
    snprintf(path, MAX_AUTO_PATH, "{%s}\n{%s}", s_szLibpath, s_szPkgpath);
    Tcl_SetVar(s_pTclinterp, "auto_path", path, TCL_GLOBAL_ONLY);
    if (Tcl_SetSystemEncoding(s_pTclinterp, "utf-8") == TCL_ERROR)
    {
        LOG_ERROR(PLID, "Tcl set utf-8 encoding failed!\n%s", Tcl_GetStringResult(s_pTclinterp));
    }
}

CEccoScriptSystem::~CEccoScriptSystem()
{
    BeginShutdown();
    while (!s_mapCommands.empty())
        RemoveCommand(s_mapCommands.begin()->first.c_str());
    Tcl_DeleteInterp(s_pTclinterp);
    s_pTclinterp = nullptr;
}

bool CEccoScriptSystem::IsActive() const
{
    return s_pTclinterp && Tcl_InterpActive(s_pTclinterp);
}

void CEccoScriptSystem::BeginShutdown()
{
    s_acceptingCommands = false;
}

void CEccoScriptSystem::Reset()
{
    const char* tcl_library = Tcl_GetVar(s_pTclinterp, "tcl_library", TCL_GLOBAL_ONLY);
    const char* tcl_pkgPath = Tcl_GetVar(s_pTclinterp, "tcl_pkgPath", TCL_GLOBAL_ONLY);
    const char* auto_path   = Tcl_GetVar(s_pTclinterp, "auto_path", TCL_GLOBAL_ONLY);

    // 保存变量值到临时缓冲区
    char saved_library[MAX_PATH]          = {0};
    char saved_pkgPath[MAX_PATH]          = {0};
    char saved_autoPath[MAX_PATH * 2 + 6] = {0};

    if (tcl_library)
        strncpy(saved_library, tcl_library, MAX_PATH - 1);
    if (tcl_pkgPath)
        strncpy(saved_pkgPath, tcl_pkgPath, MAX_PATH - 1);
    if (auto_path)
        strncpy(saved_autoPath, auto_path, sizeof(saved_autoPath) - 1);

    Tcl_DeleteInterp(s_pTclinterp);
    s_pTclinterp = Tcl_CreateInterp();

    if (saved_library[0])
        Tcl_SetVar(s_pTclinterp, "tcl_library", saved_library, TCL_GLOBAL_ONLY);
    if (saved_pkgPath[0])
        Tcl_SetVar(s_pTclinterp, "tcl_pkgPath", saved_pkgPath, TCL_GLOBAL_ONLY);
    if (saved_autoPath[0])
        Tcl_SetVar(s_pTclinterp, "auto_path", saved_autoPath, TCL_GLOBAL_ONLY);

    Tcl_SetVar(s_pTclinterp, "tcl_interactive", "0", TCL_GLOBAL_ONLY);

    if (Tcl_Init(s_pTclinterp) == TCL_ERROR)
    {
        LOG_DEVELOPER(PLID, "Tcl init failed after reset!\n%s", Tcl_GetStringResult(s_pTclinterp));
        return;
    }
    if (Tcl_SetSystemEncoding(s_pTclinterp, "utf-8") == TCL_ERROR)
    {
        LOG_DEVELOPER(PLID, "Tcl set utf-8 encoding failed after reset!\n%s", Tcl_GetStringResult(s_pTclinterp));
    }
    ReregisterCommands();
}

// TCL命令处理器 - 公共逻辑提取
int CEccoScriptSystem::TclCommandHandler(ClientData clientData, Tcl_Interp* interp, int argc, const char* argv[])
try
{
    const auto   cmd        = static_cast<CScriptCommandBinding*>(clientData)->command;
    const size_t given_args = static_cast<size_t>(argc - 1);
    if (!s_acceptingCommands)
        return TCL_ERROR;

    if (given_args < cmd->min_args || given_args > cmd->required_args.size())
    {
        Tcl_SetErrorCode(s_pTclinterp, "arguments count not match", nullptr);
        Tcl_AddErrorInfo(s_pTclinterp, "Require argument: ");
        Tcl_AddErrorInfo(s_pTclinterp, cmd->args_str.c_str());
        return TCL_ERROR;
    }

    std::vector<IEccoScriptSystem::ScriptContent> argValues;
    argValues.reserve(given_args);
    for (int i = 1; i < argc; i++)
    {
        const char* arg = argv[i];
        if (arg == nullptr)
        {
            Tcl_SetErrorCode(s_pTclinterp, "Argument is NULL", nullptr);
            Tcl_AddErrorInfo(s_pTclinterp, "Require argument: ");
            Tcl_AddErrorInfo(s_pTclinterp, cmd->args_str.c_str());
            return TCL_ERROR;
        }

        IEccoScriptSystem::ScriptArgType type = cmd->required_args[i - 1];
        IEccoScriptSystem::ScriptContent item{};
        switch (type)
        {
            case IEccoScriptSystem::ScriptArgType::Int:
            {
                char* endptr = nullptr;
                long  val    = strtol(arg, &endptr, 0);
                if (*endptr != '\0')
                {
                    Tcl_SetErrorCode(s_pTclinterp, "Argument not match the symbol", nullptr);
                    Tcl_AddErrorInfo(s_pTclinterp, "Require argument: ");
                    Tcl_AddErrorInfo(s_pTclinterp, cmd->args_str.c_str());
                    return TCL_ERROR;
                }
                item.type     = IEccoScriptSystem::ScriptArgType::Int;
                item.intValue = static_cast<int>(val);
                argValues.push_back(item);
                break;
            }
            case IEccoScriptSystem::ScriptArgType::Double:
            {
                char*  endptr = nullptr;
                double val    = strtod(arg, &endptr);
                if (*endptr != '\0')
                {
                    Tcl_SetErrorCode(s_pTclinterp, "Argument not match the symbol", nullptr);
                    Tcl_AddErrorInfo(s_pTclinterp, "Require argument: ");
                    Tcl_AddErrorInfo(s_pTclinterp, cmd->args_str.c_str());
                    return TCL_ERROR;
                }
                item.type        = IEccoScriptSystem::ScriptArgType::Double;
                item.doubleValue = val;
                argValues.push_back(item);
                break;
            }
            case IEccoScriptSystem::ScriptArgType::Float:
            {
                char* endptr = nullptr;
                float val    = strtof(arg, &endptr);
                if (*endptr != '\0')
                {
                    Tcl_SetErrorCode(s_pTclinterp, "Argument not match the symbol", nullptr);
                    Tcl_AddErrorInfo(s_pTclinterp, "Require argument: ");
                    Tcl_AddErrorInfo(s_pTclinterp, cmd->args_str.c_str());
                    return TCL_ERROR;
                }
                item.type       = IEccoScriptSystem::ScriptArgType::Float;
                item.floatValue = val;
                argValues.push_back(item);
                break;
            }
            case IEccoScriptSystem::ScriptArgType::Boolean:
            {
                std::string lowerArg = arg;
                std::transform(lowerArg.begin(), lowerArg.end(), lowerArg.begin(), ::tolower);
                bool val       = (lowerArg == "1" || lowerArg == "true" || lowerArg == "yes");
                item.type      = IEccoScriptSystem::ScriptArgType::Boolean;
                item.boolValue = val;
                argValues.push_back(item);
                break;
            }
            default:
            case IEccoScriptSystem::ScriptArgType::String:
            {
                item.type     = IEccoScriptSystem::ScriptArgType::String;
                item.strValue = arg;
                argValues.push_back(item);
                break;
            }
        }
    }

    std::vector<IEccoScriptSystem::ScriptContent*> argPtrs;
    argPtrs.reserve(argValues.size());
    for (auto& item : argValues)
    {
        argPtrs.push_back(&item);
    }

    IEccoScriptSystem::ScriptContent* const* argv2 = argPtrs.data();
    auto                                     ret   = cmd->callback(cmd->interface, static_cast<int>(argPtrs.size()), argv2, cmd->user_args);
    return static_cast<int>(ret);
}

catch (...)
{
    // 先让 Tcl 展开自身的求值栈，再从 C++ 的 Eval 传回原始异常。
    auto* exception = TclEvaluationScope::current;
    if (!exception || !*exception)
    {
        if (exception)
            *exception = std::current_exception();
        Tcl_CancelEval(interp, nullptr, nullptr, TCL_CANCEL_UNWIND);
    }
    return TCL_ERROR;
}

void CEccoScriptSystem::ReregisterCommands()
{
    const auto commands = s_mapCommands;
    for (const auto& [name, cmd] : commands)
    {
        const auto it = s_mapCommands.find(name);
        if (it != s_mapCommands.end() && it->second == cmd)
            BindScriptCommand(s_pTclinterp, cmd, TclCommandHandler);
    }
}

void CEccoScriptSystem::CreateCommand(const char* name, const char* symbol, const char* description, fnFunc callback, void* user_args)
{
    auto cmd         = std::make_shared<CScriptCmd>();
    cmd->interface   = this;
    cmd->name        = name;
    cmd->description = description;
    cmd->symbol      = symbol;
    cmd->callback    = callback;
    cmd->user_args   = user_args;
    std::vector<std::string> split{};
    std::stringstream        ss(symbol);
    std::string              item;
    while (std::getline(ss, item, ','))
    {
        size_t start = item.find_first_not_of(" \t");
        size_t end   = item.find_last_not_of(" \t");
        if (start != std::string::npos && end != std::string::npos)
        {
            std::string s = item.substr(start, end - start + 1);
            if (s.find('=') == std::string::npos)
                cmd->min_args++;
            size_t space = s.find(' ');
            if (space != std::string::npos)
                split.push_back(s.substr(0, space));
            else
                split.push_back(s);
            cmd->args_str += *split.rbegin() + ", ";
        }
    }
    if (!cmd->args_str.empty())
        cmd->args_str = cmd->args_str.substr(0, cmd->args_str.size() - 2);
    for (auto& s : split)
    {
        if (!strcmp(s.c_str(), "int"))
            cmd->required_args.push_back(IEccoScriptSystem::ScriptArgType::Int);
        else if (!strcmp(s.c_str(), "string"))
            cmd->required_args.push_back(IEccoScriptSystem::ScriptArgType::String);
        else if (!strcmp(s.c_str(), "double"))
            cmd->required_args.push_back(IEccoScriptSystem::ScriptArgType::Double);
        else if (!strcmp(s.c_str(), "float"))
            cmd->required_args.push_back(IEccoScriptSystem::ScriptArgType::Float);
        else if (!strcmp(s.c_str(), "bool"))
            cmd->required_args.push_back(IEccoScriptSystem::ScriptArgType::Boolean);
        else
        {
            LOG_DEVELOPER(PLID, "Unknown script command argument type: %s in command %s", s.c_str(), name);
            return;
        }
    }

    RemoveCommand(cmd->name.c_str());
    if (s_mapCommands.emplace(cmd->name, cmd).second)
        BindScriptCommand(s_pTclinterp, cmd, TclCommandHandler);
}
void CEccoScriptSystem::RemoveCommand(const char* name)
{
    auto it = s_mapCommands.find(name);
    if (it != s_mapCommands.end())
    {
        const auto cmd = it->second;
        s_mapCommands.erase(it);
        if (const auto binding = cmd->binding)
            Tcl_DeleteCommandFromToken(binding->interp, binding->token);
    }
}
CEccoScriptSystem::Result CEccoScriptSystem::Eval(const char* content)
{
    TclEvaluationScope evaluation;
    auto               releaseScript = [](Tcl_Obj* script) {
        Tcl_DecrRefCount(script);
    };
    std::unique_ptr<Tcl_Obj, decltype(releaseScript)> script(Tcl_NewStringObj(content, TCL_INDEX_NONE), releaseScript);
    Tcl_IncrRefCount(script.get());
    // 对象求值结束于最外层时，Tcl 会清除取消标志，让下一次求值可继续使用解释器。
    auto result = Tcl_EvalObjEx(s_pTclinterp, script.get(), 0);
    if (*TclEvaluationScope::current)
        std::rethrow_exception(*TclEvaluationScope::current);
    if (result == TCL_ERROR)
    {
        const char* errorInfo = Tcl_GetVar(s_pTclinterp, "errorInfo", TCL_GLOBAL_ONLY);
        const char* errorCode = Tcl_GetVar(s_pTclinterp, "errorCode", TCL_GLOBAL_ONLY);
        LOG_DEVELOPER(PLID, "Error when eval script, code: %s\n%s\n", errorCode, errorInfo);
    }
    return (Result)result;
}
void CEccoScriptSystem::ThrowError(const char* code, const char* msg)
{
    Tcl_SetErrorCode(s_pTclinterp, code, nullptr);
    Tcl_AddErrorInfo(s_pTclinterp, msg);
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewObject()
{
    return Tcl_NewObj();
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewIntObject(int value)
{
    return Tcl_NewIntObj(value);
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewStringObject(const char* value, size_t len)
{
    return Tcl_NewStringObj(value, len);
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewDoubleObject(double value)
{
    return Tcl_NewDoubleObj(value);
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewDictObject()
{
    return Tcl_NewDictObj();
}
void CEccoScriptSystem::SetDictValue(Object* dict, const char* key, Object* value)
{
    Tcl_DictObjPut(s_pTclinterp, static_cast<Tcl_Obj*>(dict), Tcl_NewStringObj(key, -1), static_cast<Tcl_Obj*>(value));
}
IEccoScriptSystem::Object* CEccoScriptSystem::GetDictValue(Object* dict, const char* key)
{
    Tcl_Obj* value = nullptr;
    //Tcl_DictObjGet 不会接管 key 对象，用完必须归还引用，否则每次查询泄漏一个 Tcl_Obj
    Tcl_Obj* keyObj = Tcl_NewStringObj(key, -1);
    int      result = Tcl_DictObjGet(s_pTclinterp, static_cast<Tcl_Obj*>(dict), keyObj, &value);
    Tcl_DecrRefCount(keyObj);
    if (result != TCL_OK || value == nullptr)
    {
        return nullptr;
    }
    return value;
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewBooleanObject(bool value)
{
    return Tcl_NewBooleanObj(value);
}
IEccoScriptSystem::Object* CEccoScriptSystem::NewListObject(size_t size, Object** list)
{
    return Tcl_NewListObj(static_cast<Tcl_Size>(size), reinterpret_cast<Tcl_Obj**>(list));
}
IEccoScriptSystem::Object* CEccoScriptSystem::GetListObject(Object* list, size_t index)
{
    Tcl_Obj* elem   = nullptr;
    int      result = Tcl_ListObjIndex(s_pTclinterp, static_cast<Tcl_Obj*>(list), static_cast<Tcl_Size>(index), &elem);
    if (result != TCL_OK || elem == nullptr)
    {
        return nullptr;
    }
    return elem;
}

void CEccoScriptSystem::AppendListObject(Object* list, Object* obj)
{
    Tcl_ListObjAppendElement(s_pTclinterp, static_cast<Tcl_Obj*>(list), static_cast<Tcl_Obj*>(obj));
}

void CEccoScriptSystem::SetListObject(Object* list, size_t index, Object* obj)
{
    Tcl_Size listLen = 0;
    Tcl_ListObjLength(s_pTclinterp, static_cast<Tcl_Obj*>(list), &listLen);
    if (index >= static_cast<size_t>(listLen))
    {
        for (Tcl_Size i = listLen; i <= static_cast<Tcl_Size>(index); ++i)
        {
            Tcl_ListObjAppendElement(s_pTclinterp, static_cast<Tcl_Obj*>(list), Tcl_NewObj());
        }
    }
    Tcl_Obj* objs[1] = {static_cast<Tcl_Obj*>(obj)};
    Tcl_ListObjReplace(s_pTclinterp, static_cast<Tcl_Obj*>(list), static_cast<Tcl_Size>(index), 1, 1, objs);
}

size_t CEccoScriptSystem::GetListSize(Object* list)
{
    Tcl_Size size = 0;
    Tcl_ListObjLength(s_pTclinterp, static_cast<Tcl_Obj*>(list), &size);
    return size;
}

void CEccoScriptSystem::SetObjectResult(Object* object)
{
    return Tcl_SetObjResult(s_pTclinterp, static_cast<Tcl_Obj*>(object));
}
void CEccoScriptSystem::SetValue(const char* name, Object* value)
{
    Tcl_SetVar2Ex(s_pTclinterp, name, nullptr, static_cast<Tcl_Obj*>(value), TCL_GLOBAL_ONLY);
}
void CEccoScriptSystem::UnsetValue(const char* name)
{
    Tcl_UnsetVar2(s_pTclinterp, name, nullptr, TCL_GLOBAL_ONLY);
}
IEccoScriptSystem::Object* CEccoScriptSystem::GetValue(const char* name)
{
    return Tcl_GetVar2Ex(s_pTclinterp, name, nullptr, TCL_GLOBAL_ONLY);
}
int CEccoScriptSystem::GetValueInt(Object* value)
{
    if (value == nullptr)
        return 0;
    int intValue = 0;
    Tcl_GetIntFromObj(s_pTclinterp, static_cast<Tcl_Obj*>(value), &intValue);
    return intValue;
}
const char* CEccoScriptSystem::GetValueString(Object* value, size_t* len)
{
    if (value == nullptr)
        return nullptr;
    Tcl_Size    tclLen = 0;
    const char* result = Tcl_GetStringFromObj(static_cast<Tcl_Obj*>(value), len ? &tclLen : nullptr);
    if (len)
        *len = tclLen > 0 ? static_cast<size_t>(tclLen) : 0;
    return result;
}
double CEccoScriptSystem::GetValueDouble(Object* value)
{
    if (value != nullptr)
    {
        double doubleValue = 0.0;
        Tcl_GetDoubleFromObj(s_pTclinterp, static_cast<Tcl_Obj*>(value), &doubleValue);
        return doubleValue;
    }
    return 0.0;
}
float CEccoScriptSystem::GetValueFloat(Object* value)
{
    if (value != nullptr)
    {
        double doubleValue = 0.0;
        Tcl_GetDoubleFromObj(s_pTclinterp, static_cast<Tcl_Obj*>(value), &doubleValue);
        return static_cast<float>(doubleValue);
    }
    return 0.0f;
}
bool CEccoScriptSystem::GetValueBoolean(Object* value)
{
    if (value != nullptr)
    {
        int boolValue = 0;
        Tcl_GetBooleanFromObj(s_pTclinterp, static_cast<Tcl_Obj*>(value), &boolValue);
        return boolValue != 0;
    }
    return false;
}
void* CEccoScriptSystem::GetScriptEngine() const
{
    return s_pTclinterp;
}

void CEccoScriptSystem::ResetEnviroment()
{
    Tcl_ResetResult(s_pTclinterp);
}
