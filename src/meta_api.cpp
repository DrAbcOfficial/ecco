// vi: set ts=4 sw=4 :
// vim: set tw=75 :

// meta_api.cpp - minimal implementation of metamod's plugin interface

// This is intended to illustrate the (more or less) bare minimum code
// required for a valid metamod plugin, and is targeted at those who want
// to port existing HL/SDK DLL code to run as a metamod plugin.

/*
 * Copyright (c) 2001-2006 Will Day <willday@hpgx.net>
 *
 *    This file is part of Metamod.
 *
 *    Metamod is free software; you can redistribute it and/or modify it
 *    under the terms of the GNU General Public License as published by the
 *    Free Software Foundation; either version 2 of the License, or (at
 *    your option) any later version.
 *
 *    Metamod is distributed in the hope that it will be useful, but
 *    WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *    General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with Metamod; if not, write to the Free Software Foundation,
 *    Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 *    In addition, as a special exception, the author gives permission to
 *    link the code of this program with the Half-Life Game Engine ("HL
 *    Engine") and Modified Game Libraries ("MODs") developed by Valve,
 *    L.L.C ("Valve").  You must obey the GNU General Public License in all
 *    respects for all of the code used other than the HL Engine and MODs
 *    from Valve.  If you modify this file, you may extend this exception
 *    to your version of the file, but you are not obligated to do so.  If
 *    you do not wish to do so, delete this exception statement from your
 *    version.
 *
 */

#include <extdll.h>   // always
#include <meta_api.h> // of course

#include "signatures.h"

#include "config/CConfig.h"
#include "plugin/plugin_system.h"
#include "scripts/tcl_loader.h"
#include "scripts/script_system.h"

#include "meta_utility.h"
#include "EccoModuleReference.h"
#include "entity_op_bridge.h"

mBOOL       dlclose_handle_invalid;
static bool s_retiredWithLiveCallbacks = false;

// Must provide at least one of these..
static META_FUNCTIONS gMetaFunctionTable = {
    NULL,                    // pfnGetEntityAPI				HL SDK; called before game DLL
    NULL,                    // pfnGetEntityAPI_Post			META; called after game DLL
    GetEntityAPI2,           // pfnGetEntityAPI2				HL SDK2; called before game DLL
    GetEntityAPI2_Post,      // pfnGetEntityAPI2_Post		META; called after game DLL
    GetNewDLLFunctions,      // pfnGetNewDLLFunctions		HL SDK2; called before game DLL
    NULL,                    // pfnGetNewDLLFunctions_Post	META; called after game DLL
    GetEngineFunctions,      // pfnGetEngineFunctions	META; called before HL engine
    GetEngineFunctions_Post, // pfnGetEngineFunctions_Post	META; called after HL engine
    NULL,                    // pfnGetStudioBlendingInterface 2022/07/02 Added by hzqst
    NULL,                    // pfnGetStudioBlendingInterface_Post 2022/07/02 Added by hzqst
};

// Description of plugin
plugin_info_t Plugin_info = {
    const_cast<char*>(META_INTERFACE_VERSION),                  // ifvers
    const_cast<char*>("Ecco"),                                  // name
    const_cast<char*>("1.0.0"),                                 // version
    const_cast<char*>("2025"),                                  // date
    const_cast<char*>("Dr.Abc"),                                // author
    const_cast<char*>("https://github.com/DrAbcOfficial/ecco"), // url
    const_cast<char*>("ECCO"),                                  // logtag, all caps please
    PT_ANYTIME,                                                 // (when) loadable
    PT_STARTUP,                                                 // (when) unloadable
};

// Global vars from metamod:
meta_globals_t*  gpMetaGlobals;   // metamod globals
gamedll_funcs_t* gpGamedllFuncs;  // gameDLL function tables
mutil_funcs_t*   gpMetaUtilFuncs; // metamod utility functions

// Metamod requesting info about this plugin:
//  ifvers			(given) interface_version metamod is using
//  pPlugInfo		(requested) struct with info about plugin
//  pMetaUtilFuncs	(given) table of utility functions provided by metamod

C_DLLEXPORT int Meta_Query(const char* interfaceVersion, plugin_info_t** pPlugInfo, mutil_funcs_t* pMetaUtilFuncs)
{
    if (!interfaceVersion || !pPlugInfo || !pMetaUtilFuncs)
        return FALSE;

    if (strcmp(interfaceVersion, META_INTERFACE_VERSION))
    {
        pMetaUtilFuncs->pfnLogError(PLID, "Meta_Query version mismatch! expect %s but got %s", META_INTERFACE_VERSION, interfaceVersion);
        return FALSE;
    }

    // Give metamod our plugin_info struct
    *pPlugInfo = &Plugin_info;
    // Get metamod utility function table.
    gpMetaUtilFuncs = pMetaUtilFuncs;

    LoadEccoConfig();
    return TRUE;
}

C_DLLEXPORT int Meta_Attach(PLUG_LOADTIME /* now */,
                            META_FUNCTIONS*  pFunctionTable,
                            meta_globals_t*  pMGlobals,
                            gamedll_funcs_t* pGamedllFuncs)
{
    if (s_retiredWithLiveCallbacks)
    {
        LOG_ERROR(PLID, "Ecco cannot be reattached until the server restarts");
        return FALSE;
    }
    if (!pMGlobals)
    {
        LOG_ERROR(PLID, "Meta_Attach called with null pMGlobals");
        return FALSE;
    }

    gpMetaGlobals = pMGlobals;

    if (!pFunctionTable)
    {
        LOG_ERROR(PLID, "Meta_Attach called with null pFunctionTable");
        return FALSE;
    }

    memcpy(pFunctionTable, &gMetaFunctionTable, sizeof(META_FUNCTIONS));

    gpGamedllFuncs = pGamedllFuncs;

    EccoEntityOp::GetEntityOpBridge().Acquire(gpMetaUtilFuncs);
    LOG_MESSAGE(PLID, "Ecco entity operation backend active: %s",
                EccoEntityOp::BackendKindName(EccoEntityOp::GetEntityOpBridge().GetBackendKind()));

    if (!LoadTCLLibrary())
        return FALSE;
    InitializeScriptSystem();
    // Load all plugins
    LoadPlugins();
    CallPluginQuery();
    // Metamod checks PT_NEVER before it honors forced unload or reload,
    // so Ecco keeps running instead of retiring until the server restarts.
    if (!CanUnloadPlugins(false))
        Plugin_info.unloadable = PT_NEVER;
    return TRUE;
}

// Metamod detaching plugin from the server.
// now		(given) current phase, ie during map, etc
// reason	(given) why detaching (refresh, console unload, forced unload, etc)
C_DLLEXPORT int Meta_Detach(PLUG_LOADTIME /* now */,
                            PL_UNLOAD_REASON reason)
{
    const bool forced = reason == PNL_RELOAD || reason == PNL_CMD_FORCED;
    if (IsScriptSystemActive())
    {
        if (forced)
        {
            // Metamod ignores a refusal for reload and forced console unload.
            // Keep the running stack, extensions and interpreter mapped until process exit.
            RetainEccoModule(&s_retiredWithLiveCallbacks);
            s_retiredWithLiveCallbacks = true;
            CanUnloadPlugins(true);
            BeginScriptSystemShutdown();
        }
        LOG_ERROR(PLID, "Cannot detach Ecco while Tcl is executing");
        return FALSE;
    }

    if (!CanUnloadPlugins(forced))
    {
        if (forced)
        {
            s_retiredWithLiveCallbacks = true;
            BeginScriptSystemShutdown();
        }
        LOG_ERROR(PLID, "Cannot detach Ecco while its AngelScript bindings are registered. Restart the server to unload them.");
        return FALSE;
    }

    UnloadPlugins();
    UnloadTCLLibrary();
    EccoEntityOp::GetEntityOpBridge().Reset();
    return TRUE;
}
