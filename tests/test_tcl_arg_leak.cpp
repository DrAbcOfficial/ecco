#include <extdll.h>
#include <meta_api.h>

#include "scripts/CEccoScriptSystem.h"
#include "scripts/tcl_loader.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>

enginefuncs_t        g_engfuncs{};
static globalvars_t  s_globals{};
globalvars_t*        gpGlobals = &s_globals;
static mutil_funcs_t s_metaUtilFuncs{};
mutil_funcs_t*       gpMetaUtilFuncs = &s_metaUtilFuncs;
plugin_info_t        Plugin_info{};
int                  g_msgTextMsg = 101;

namespace
{
std::atomic<bool>         g_trackAllocations{false};
std::atomic<std::int64_t> g_liveAllocCount{0};

constexpr std::size_t kAllocHeaderSize = 16;

void* TrackedAlloc(std::size_t size)
{
    const std::size_t total = size + kAllocHeaderSize;
    void*             raw   = std::malloc(total);
    if (!raw)
        return nullptr;
    auto*      header  = static_cast<std::size_t*>(raw);
    const bool tracked = g_trackAllocations.load(std::memory_order_relaxed);
    header[0]          = tracked ? 1u : 0u;
    if (tracked)
        g_liveAllocCount.fetch_add(1, std::memory_order_relaxed);
    return static_cast<unsigned char*>(raw) + kAllocHeaderSize;
}

void TrackedFree(void* ptr) noexcept
{
    if (!ptr)
        return;
    unsigned char* base   = static_cast<unsigned char*>(ptr) - kAllocHeaderSize;
    auto*          header = reinterpret_cast<std::size_t*>(base);
    if (header[0] != 0u)
        g_liveAllocCount.fetch_sub(1, std::memory_order_relaxed);
    std::free(base);
}
} // namespace

void* operator new(std::size_t size)
{
    void* p = TrackedAlloc(size);
    if (!p)
        throw std::bad_alloc();
    return p;
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return TrackedAlloc(size);
}

void operator delete(void* ptr) noexcept
{
    TrackedFree(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept
{
    TrackedFree(ptr);
}

void operator delete(void* ptr, const std::nothrow_t&) noexcept
{
    TrackedFree(ptr);
}

void* operator new[](std::size_t size)
{
    void* p = TrackedAlloc(size);
    if (!p)
        throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return TrackedAlloc(size);
}

void operator delete[](void* ptr) noexcept
{
    TrackedFree(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept
{
    TrackedFree(ptr);
}

void operator delete[](void* ptr, const std::nothrow_t&) noexcept
{
    TrackedFree(ptr);
}

namespace
{
constexpr int kSkipReturnCode = 77;
std::string   g_mockGameDir;

void Check(bool condition, const char* message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

void MockLog(plid_t, const char*, ...) {}
void MockAlert(ALERT_TYPE, const char*, ...) {}

const char* MockGetGameInfo(plid_t, ginfo_t type)
{
    if (type == GINFO_GAMEDIR)
        return g_mockGameDir.c_str();
    return "";
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2 || !argv[1] || argv[1][0] == '\0')
    {
        std::puts("SKIP: Tcl 9.1 runtime directory was not provided; skipping issue #13 leak test.");
        return kSkipReturnCode;
    }

    std::error_code       ec;
    std::filesystem::path mockRoot = std::filesystem::temp_directory_path(ec) / "ecco-test-tcl-arg-leak";
    std::filesystem::remove_all(mockRoot, ec);
    const std::filesystem::path tclDst = mockRoot / "addons" / "ecco" / "tcl";
    std::filesystem::create_directories(tclDst.parent_path(), ec);
    Check(!ec, "create mock tcl parent directory");
    std::filesystem::copy(argv[1], tclDst, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
    Check(!ec, "stage Tcl runtime for leak test");

    g_mockGameDir                   = mockRoot.string();
    g_engfuncs.pfnAlertMessage      = MockAlert;
    s_metaUtilFuncs.pfnLogConsole   = MockLog;
    s_metaUtilFuncs.pfnLogMessage   = MockLog;
    s_metaUtilFuncs.pfnLogError     = MockLog;
    s_metaUtilFuncs.pfnLogDeveloper = MockLog;
    s_metaUtilFuncs.pfnGetGameInfo  = MockGetGameInfo;

    Check(LoadTCLLibrary(), "issue13 load bundled Tcl 9.1 runtime");
    {
        CEccoScriptSystem scriptSys;

        struct CallState
        {
            int         calls = 0;
            int         a     = 0;
            double      b     = 0.0;
            float       c     = 0.0f;
            std::string d;
        } state;

        scriptSys.CreateCommand(
            "test_multi",
            "int a, double b, float c, string d",
            "test command",
            [](IEccoScriptSystem*, int argc, IEccoScriptSystem::ScriptContent* const* argv, void* userArgs) {
                auto* st = static_cast<CallState*>(userArgs);
                ++st->calls;
                Check(argc == 4, "issue13 callback received 4 args");
                st->a = argv[0]->intValue;
                st->b = argv[1]->doubleValue;
                st->c = argv[2]->floatValue;
                st->d = argv[3]->strValue;
                return IEccoScriptSystem::Result::OK;
            },
            &state);

        // Warm-up valid and error paths before measuring heap deltas.
        Check(scriptSys.Eval("test_multi 42 3.5 1.25 hello") == IEccoScriptSystem::Result::OK, "issue13 valid call succeeds");
        Check(state.calls == 1 && state.a == 42 && state.b == 3.5 && state.c == 1.25f && state.d == "hello",
              "issue13 valid argument values match");
        Check(scriptSys.Eval("test_multi 42 not_a_double 1.25 hello") == IEccoScriptSystem::Result::Error,
              "issue13 warm-up error call fails as expected");
        const char* errCode = scriptSys.GetValueString(scriptSys.GetValue("errorCode"), nullptr);
        const char* errInfo = scriptSys.GetValueString(scriptSys.GetValue("errorInfo"), nullptr);
        Check(errCode && std::strstr(errCode, "Argument not match the symbol") != nullptr,
              "issue13 preserves original Tcl errorCode on arg conversion failure");
        Check(errInfo && std::strstr(errInfo, "Require argument: int, double, float, string") != nullptr,
              "issue13 preserves original Tcl errorInfo on arg conversion failure");

        // Enable C++ heap tracking and repeat failing multi-arg conversions many times.
        g_liveAllocCount.store(0, std::memory_order_seq_cst);
        g_trackAllocations.store(true, std::memory_order_seq_cst);

        for (int i = 0; i < 256; ++i)
        {
            Check(scriptSys.Eval("test_multi 42 not_a_double 1.25 hello") == IEccoScriptSystem::Result::Error,
                  "issue13 failing on 2nd arg returns TCL_ERROR");
            Check(scriptSys.Eval("test_multi 42 3.5 not_a_float hello") == IEccoScriptSystem::Result::Error,
                  "issue13 failing on 3rd arg returns TCL_ERROR");
        }

        g_trackAllocations.store(false, std::memory_order_seq_cst);
        const std::int64_t leakedAllocs = g_liveAllocCount.load(std::memory_order_seq_cst);
        Check(state.calls == 1, "issue13 callback was not invoked on parse failures");
        Check(leakedAllocs == 0, "issue13 zero C++ heap allocations leaked across repeated later-arg parse failures");

        struct FrameAbort
        {
            int token;
        };
        constexpr int abortToken = 42;
        scriptSys.CreateCommand("abort_frame", "", "abort the host frame", [](IEccoScriptSystem*, int, IEccoScriptSystem::ScriptContent* const*, void*) -> IEccoScriptSystem::Result {
            throw FrameAbort{abortToken};
        });
        scriptSys.CreateCommand("nested_eval", "", "evaluate a nested script", [](IEccoScriptSystem* system, int, IEccoScriptSystem::ScriptContent* const*, void*) {
            return system->Eval("catch {abort_frame}; set ran_after_inner_abort 1");
        });
        bool caughtFrameAbort = false;
        try
        {
            scriptSys.Eval("catch {nested_eval}; set ran_after_outer_abort 1");
        }
        catch (const FrameAbort& abort)
        {
            caughtFrameAbort = abort.token == abortToken;
        }
        Check(caughtFrameAbort, "nested Tcl evaluation propagates the original C++ exception");
        Check(!scriptSys.IsActive(), "Tcl completed its own stack cleanup before the exception escaped");
        Check(scriptSys.GetValue("ran_after_inner_abort") == nullptr && scriptSys.GetValue("ran_after_outer_abort") == nullptr,
              "Tcl catch cannot resume either evaluation after a frame abort");
        Check(scriptSys.Eval("test_multi 42 3.5 1.25 hello") == IEccoScriptSystem::Result::OK && state.calls == 2,
              "the interpreter can run the next command after an abort");

        scriptSys.RemoveCommand("test_multi");
    }
    UnloadTCLLibrary();

    std::filesystem::remove_all(mockRoot, ec);
    std::puts("Ecco Tcl later-arg parse failure leak test (#13) passed.");
    return 0;
}
