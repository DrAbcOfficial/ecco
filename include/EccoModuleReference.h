#pragma once

#ifdef _WIN32
#    include <windows.h>
#else
#    include <dlfcn.h>
#endif

inline void* RetainEccoModule(const void* address)
{
#ifdef _WIN32
    HMODULE handle = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, static_cast<LPCSTR>(address), &handle))
        return handle;
#else
    Dl_info info{};
    if (dladdr(address, &info))
        return dlopen(info.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
#endif
    return nullptr;
}

inline void ReleaseEccoModule(void* handle)
{
    if (!handle)
        return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}
