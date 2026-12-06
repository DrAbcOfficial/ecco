cmake_minimum_required(VERSION 3.21)
option(FORMAT_VALIDATION_ONLY "Configure formatting without native dependencies" OFF)
if(FORMAT_VALIDATION_ONLY)
    project(EccoFormat LANGUAGES NONE)
    include(cmake/FormatValidation.cmake)
    return()
endif()

foreach(_dep
    "metamod/cmake/Platform.cmake"
    "asext/cmake/SDK.cmake"
    "thirdparty/tomlplusplus/toml.hpp"
    "thirdparty/tcl/generic/tclPlatDecls.h"
)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_dep}")
        message(FATAL_ERROR "Missing dependency (${_dep}). Initialize dependencies with git submodule update --init --recursive.")
    endif()
endforeach()

set(METAMOD_SOURCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/metamod")
set(ASEXT_SOURCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/asext")
include("${METAMOD_SOURCE_PATH}/cmake/Platform.cmake")
project(ecco LANGUAGES C CXX)
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Ecco requires 32-bit x86 (Win32 / Linux i386) or 64-bit x64 (Win64 / Linux x86_64) compilation.")
endif()

include("${METAMOD_SOURCE_PATH}/cmake/Build.cmake")
mmfg_configure_install_layout()

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(ECCO_ARCH x64)
else()
    set(ECCO_ARCH x86)
endif()

if(WIN32)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(ECCO_ARCH_SUBDIR win64)
    else()
        set(ECCO_ARCH_SUBDIR win32)
    endif()
else()
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(ECCO_ARCH_SUBDIR linux64)
    else()
        set(ECCO_ARCH_SUBDIR linux)
    endif()
endif()

include("${ASEXT_SOURCE_PATH}/cmake/GoldSrcExt.cmake")
include("${METAMOD_SOURCE_PATH}/cmake/SDK.cmake")
add_subdirectory(metamod)
add_subdirectory(asext)

add_library(ecco_entity_op STATIC
    src/entity_op_bridge.cpp
    src/entity_op_bridge.h
    src/legacy_sven_entity.h
)
set_target_properties(ecco_entity_op PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(ecco_entity_op PUBLIC cxx_std_20)
target_include_directories(ecco_entity_op PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ecco_entity_op PUBLIC Metamod::SDK GoldSrcExt::Headers)
if(MSVC)
    target_compile_definitions(ecco_entity_op PRIVATE
        WIN32 _CRT_SECURE_NO_WARNINGS
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<NOT:$<CONFIG:Debug>>:NDEBUG>
    )
    target_compile_options(ecco_entity_op PRIVATE /W3 /Zi /MP)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(ecco_entity_op PRIVATE
        PLATFORM_POSIX LINUX _LINUX
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<NOT:$<CONFIG:Debug>>:NDEBUG>
    )
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        target_compile_options(ecco_entity_op PRIVATE
            -m64 -fno-exceptions -fno-rtti -fvisibility=hidden -g
            $<$<NOT:$<CONFIG:Debug>>:-O2>
        )
    else()
        target_compile_options(ecco_entity_op PRIVATE
            -m32 -march=i686 -mtune=generic -msse -msse2
            -fno-exceptions -fno-rtti -fvisibility=hidden -g
            $<$<NOT:$<CONFIG:Debug>>:-O2>
        )
    endif()
endif()
mmfg_assign_source_groups(ecco_entity_op)

function(ecco_configure_extension target output_name enable_exceptions)
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${output_name}"
        PREFIX ""
        DEBUG_POSTFIX ""
        POSITION_INDEPENDENT_CODE ON
    )
    target_compile_features(${target} PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_definitions(${target} PRIVATE
            WIN32 _WINDOWS _USRDLL _CRT_SECURE_NO_WARNINGS
            $<$<CONFIG:Debug>:_DEBUG>
            $<$<NOT:$<CONFIG:Debug>>:NDEBUG>
        )
        target_compile_options(${target} PRIVATE /W3 /Zi /MP)
        if(enable_exceptions)
            target_compile_options(${target} PRIVATE /EHsc)
        endif()
        target_link_options(${target} PRIVATE /DEBUG)
        set_target_properties(${target} PROPERTIES
            PDB_NAME "${output_name}"
            COMPILE_PDB_NAME "${output_name}_compile"
        )
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(${target} PRIVATE
            PLATFORM_POSIX LINUX _LINUX
            $<$<CONFIG:Debug>:_DEBUG>
            $<$<NOT:$<CONFIG:Debug>>:NDEBUG>
        )
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_options(${target} PRIVATE
                -m64 -fno-rtti -fvisibility=hidden -g
                $<$<NOT:$<CONFIG:Debug>>:-O2>
            )
            target_link_options(${target} PRIVATE -m64)
        else()
            target_compile_options(${target} PRIVATE
                -m32 -march=i686 -mtune=generic -msse -msse2
                -fno-rtti -fvisibility=hidden -g
                $<$<NOT:$<CONFIG:Debug>>:-O2>
            )
            target_link_options(${target} PRIVATE -m32)
        endif()
        if(enable_exceptions)
            # GoldSrc frame aborts unwind across the extension and host with the shared C++ runtime.
            target_compile_options(${target} PRIVATE -fexceptions)
        else()
            target_compile_options(${target} PRIVATE -fno-exceptions)
            target_link_options(${target} PRIVATE -static-libgcc -static-libstdc++)
        endif()
    endif()
    install(TARGETS ${target}
        RUNTIME DESTINATION "addons/ecco/extensions/${ECCO_ARCH_SUBDIR}"
        LIBRARY DESTINATION "addons/ecco/extensions/${ECCO_ARCH_SUBDIR}"
    )
    if(MSVC)
        install(FILES "$<TARGET_PDB_FILE:${target}>"
            DESTINATION "addons/ecco/extensions/${ECCO_ARCH_SUBDIR}"
            OPTIONAL
        )
    endif()
endfunction()

add_library(ecco SHARED
    include/api/HookDef.h
    include/api/IEccoBaseExcutor.h
    include/api/IEccoFuncs.h
    include/api/IEccoPlugin.h
    include/api/IEccoScriptSystem.h
    include/api/IPlayerStorageItem.h
    src/CEccoFuncs.cpp
    src/CEccoFuncs.h
    src/command/CEccoBaseCommand.cpp
    src/command/CEccoBaseCommand.h
    src/command/CEccoClientCommand.cpp
    src/command/CEccoClientCommand.h
    src/command/CEccoServerCommand.cpp
    src/command/CEccoServerCommand.h
    src/command/command_system.h
    src/command/commands.cpp
    src/config/CConfig.cpp
    src/config/CConfig.h
    src/dllapi.cpp
    src/dlldef.h
    src/engine_api.cpp
    src/enginedef.h
    src/h_export.cpp
    src/hud/CHudNumber.cpp
    src/hud/CHudNumber.h
    src/hud/hud.cpp
    src/hud/hud.h
    src/info_name.h
    src/lang/lang.cpp
    src/lang/lang.h
    src/menu/MenuParser.cpp
    src/menu/MenuParser.h
    src/menu/executor/CBaseEccoExecutor.cpp
    src/menu/executor/CBaseEccoExecutor.h
    src/menu/executor/CEccoBackExecutor.cpp
    src/menu/executor/CEccoBackExecutor.h
    src/menu/executor/CEccoScriptExecutor.cpp
    src/menu/executor/CEccoScriptExecutor.h
    src/menu/executor/CEccoTextMenuExecutor.cpp
    src/menu/executor/CEccoTextMenuExecutor.h
    src/meta_api.cpp
    src/meta_utility.cpp
    src/meta_utility.h
    src/plugin/hook.cpp
    src/plugin/plugin_system.cpp
    src/plugin/plugin_system.h
    src/scripts/CEccoScriptItem.cpp
    src/scripts/CEccoScriptItem.h
    src/scripts/CEccoScriptSystem.cpp
    src/scripts/CEccoScriptSystem.h
    src/scripts/script_system.cpp
    src/scripts/script_system.h
    src/scripts/tclDecls_dynamic.h
    src/scripts/tcl_dynamic.h
    src/scripts/tcl_loader.cpp
    src/scripts/tcl_loader.h
    src/sdk_util.cpp
    src/signatures.h
    src/storage/CPlayerStorageItem.cpp
    src/storage/CPlayerStorageItem.h
    src/storage/ScopedFile.h
    src/storage/Storage.cpp
    src/storage/Storage.h
    src/timer/Scheduler.cpp
    src/timer/Scheduler.h
    src/timer/Timer.cpp
    src/timer/Timer.h
)
mmfg_configure_target(ecco)
target_compile_features(ecco PRIVATE cxx_std_20)
target_include_directories(ecco PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty"
    "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/tcl/generic"
)
target_link_libraries(ecco PRIVATE ecco_entity_op Metamod::SDK ${CMAKE_DL_LIBS})
if(WIN32)
    target_sources(ecco PRIVATE src/dllmain.cpp)
    target_link_options(ecco PRIVATE "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/src/ecco.def")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Ecco relies on C++ exceptions (tomlplusplus, config/script parsing) and RTTI (dynamic_cast).
    target_compile_options(ecco PRIVATE -fexceptions -frtti)
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    mmfg_add_gamedata(ecco scripts/manifests/ecco.json)
endif()
mmfg_assign_source_groups(ecco)

add_library(ecco_base SHARED
    extensions/base/plugin.cpp
)
ecco_configure_extension(ecco_base base FALSE)
target_include_directories(ecco_base PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(ecco_base PRIVATE ecco_entity_op Metamod::SDK)
if(WIN32)
    target_sources(ecco_base PRIVATE extensions/base/dllmain.cpp)
endif()
mmfg_assign_source_groups(ecco_base)

add_library(ecco_angelscript SHARED
    extensions/angelscript/plugin.cpp
    extensions/angelscript/angelscript/angelscript.cpp
    extensions/angelscript/angelscript/angelscript.hpp
)
ecco_configure_extension(ecco_angelscript angelscript TRUE)
target_include_directories(ecco_angelscript PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/extensions/angelscript"
)
target_link_libraries(ecco_angelscript PRIVATE ASExt::SDK)
if(WIN32)
    target_sources(ecco_angelscript PRIVATE extensions/angelscript/dllmain.cpp)
endif()
mmfg_assign_source_groups(ecco_angelscript)

option(ECCO_BUILD_TCL "Build bundled Tcl 9.1 runtime" ON)
set(ECCO_TCL_STAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/vendor/tcl-stage")
if(ECCO_BUILD_TCL)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    add_custom_target(ecco_tcl ALL
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/build_tcl.py"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/tcl"
            --work-dir "${CMAKE_CURRENT_BINARY_DIR}/vendor/tcl"
            --stage-dir "${ECCO_TCL_STAGE_DIR}"
            --arch "${ECCO_ARCH}"
            --config "$<CONFIG>"
        COMMENT "Building bundled Tcl 9.1 runtime (${ECCO_ARCH_SUBDIR})"
        VERBATIM
    )
    install(DIRECTORY "${ECCO_TCL_STAGE_DIR}/runtime/" DESTINATION addons/ecco/tcl)
endif()

install(FILES assets/plugins.ini.example DESTINATION addons/metamod)
install(DIRECTORY assets/ecco/ DESTINATION addons/ecco)
install(DIRECTORY sven_scripts/ DESTINATION sven_scripts)
install(DIRECTORY wiki/ DESTINATION wiki)
install(FILES assets/logo.png DESTINATION assets)
install(FILES README.md LICENSE THIRD_PARTY.md DESTINATION .)
install(FILES metamod/LICENSE DESTINATION licenses RENAME metamod-LICENSE)
install(FILES asext/LICENSE DESTINATION licenses RENAME asext-LICENSE)
install(FILES thirdparty/tcl/license.terms DESTINATION licenses RENAME tcl-LICENSE)
install(FILES thirdparty/tomlplusplus/LICENSE DESTINATION licenses RENAME tomlplusplus-LICENSE)
install(FILES licenses/astemplate-LICENSE DESTINATION licenses)

option(ECCO_BUILD_TESTS "Build the plugin ABI smoke test" ON)
if(ECCO_BUILD_TESTS)
    enable_testing()
    add_executable(test_entity_op_bridge tests/test_entity_op_bridge.cpp)
    target_compile_features(test_entity_op_bridge PRIVATE cxx_std_20)
    target_link_libraries(test_entity_op_bridge PRIVATE ecco_entity_op)
    if(NOT WIN32)
        target_compile_definitions(test_entity_op_bridge PRIVATE PLATFORM_POSIX LINUX _LINUX)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_options(test_entity_op_bridge PRIVATE -m64)
            target_link_options(test_entity_op_bridge PRIVATE -m64)
        else()
            target_compile_options(test_entity_op_bridge PRIVATE -m32)
            target_link_options(test_entity_op_bridge PRIVATE -m32)
        endif()
    endif()
    add_test(NAME test_entity_op_bridge COMMAND test_entity_op_bridge)

    add_executable(test_core_fixes
        tests/test_core_fixes.cpp
        src/config/CConfig.cpp
        src/lang/lang.cpp
        src/menu/MenuParser.cpp
        src/menu/executor/CBaseEccoExecutor.cpp
        src/menu/executor/CEccoBackExecutor.cpp
        src/menu/executor/CEccoScriptExecutor.cpp
        src/menu/executor/CEccoTextMenuExecutor.cpp
        src/meta_utility.cpp
        src/plugin/hook.cpp
        src/scripts/CEccoScriptItem.cpp
        src/storage/CPlayerStorageItem.cpp
        src/storage/Storage.cpp
    )
    target_compile_features(test_core_fixes PRIVATE cxx_std_20)
    target_include_directories(test_core_fixes PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty"
    )
    target_link_libraries(test_core_fixes PRIVATE ecco_entity_op Metamod::SDK ${CMAKE_DL_LIBS})
    if(MSVC)
        target_compile_definitions(test_core_fixes PRIVATE WIN32 _CRT_SECURE_NO_WARNINGS)
    elseif(NOT WIN32)
        target_compile_definitions(test_core_fixes PRIVATE PLATFORM_POSIX LINUX _LINUX)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_options(test_core_fixes PRIVATE -m64 -fexceptions -frtti)
            target_link_options(test_core_fixes PRIVATE -m64)
        else()
            target_compile_options(test_core_fixes PRIVATE -m32 -fexceptions -frtti)
            target_link_options(test_core_fixes PRIVATE -m32)
        endif()
    endif()
    add_test(NAME test_core_fixes COMMAND test_core_fixes)

    add_executable(test_tcl_arg_leak
        tests/test_tcl_arg_leak.cpp
        src/config/CConfig.cpp
        src/meta_utility.cpp
        src/scripts/CEccoScriptSystem.cpp
        src/scripts/tcl_loader.cpp
    )
    target_compile_features(test_tcl_arg_leak PRIVATE cxx_std_20)
    target_include_directories(test_tcl_arg_leak PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/tcl/generic"
    )
    target_link_libraries(test_tcl_arg_leak PRIVATE ecco_entity_op Metamod::SDK ${CMAKE_DL_LIBS})
    if(MSVC)
        target_compile_definitions(test_tcl_arg_leak PRIVATE WIN32 _CRT_SECURE_NO_WARNINGS)
    elseif(NOT WIN32)
        target_compile_definitions(test_tcl_arg_leak PRIVATE PLATFORM_POSIX LINUX _LINUX)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_options(test_tcl_arg_leak PRIVATE -m64 -fexceptions -frtti)
            target_link_options(test_tcl_arg_leak PRIVATE -m64)
        else()
            target_compile_options(test_tcl_arg_leak PRIVATE -m32 -fexceptions -frtti)
            target_link_options(test_tcl_arg_leak PRIVATE -m32)
        endif()
    endif()
    if(ECCO_BUILD_TCL)
        add_dependencies(test_tcl_arg_leak ecco_tcl)
        add_test(NAME test_tcl_arg_leak COMMAND test_tcl_arg_leak "${ECCO_TCL_STAGE_DIR}/runtime")
    else()
        add_test(NAME test_tcl_arg_leak COMMAND test_tcl_arg_leak)
    endif()
    set_tests_properties(test_tcl_arg_leak PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_angelscript_tcl_commands
        tests/test_angelscript_tcl_commands.cpp
        extensions/angelscript/angelscript/angelscript.cpp
    )
    target_compile_features(test_angelscript_tcl_commands PRIVATE cxx_std_20)
    target_include_directories(test_angelscript_tcl_commands PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/extensions/angelscript"
    )
    target_link_libraries(test_angelscript_tcl_commands PRIVATE ASExt::SDK)
    if(MSVC)
        target_compile_definitions(test_angelscript_tcl_commands PRIVATE WIN32 _CRT_SECURE_NO_WARNINGS)
    elseif(NOT WIN32)
        target_compile_definitions(test_angelscript_tcl_commands PRIVATE PLATFORM_POSIX LINUX _LINUX)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_options(test_angelscript_tcl_commands PRIVATE -m64)
            target_link_options(test_angelscript_tcl_commands PRIVATE -m64)
        else()
            target_compile_options(test_angelscript_tcl_commands PRIVATE -m32)
            target_link_options(test_angelscript_tcl_commands PRIVATE -m32)
        endif()
    endif()
    add_test(NAME test_angelscript_tcl_commands COMMAND test_angelscript_tcl_commands)

    add_executable(plugin-smoke tests/plugin_smoke.cpp)
    target_compile_features(plugin-smoke PRIVATE cxx_std_20)
    target_include_directories(plugin-smoke PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_link_libraries(plugin-smoke PRIVATE ASExt::SDK ${CMAKE_DL_LIBS})
    if(NOT WIN32)
        target_compile_definitions(plugin-smoke PRIVATE PLATFORM_POSIX LINUX _LINUX)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_options(plugin-smoke PRIVATE -m64)
            target_link_options(plugin-smoke PRIVATE -m64)
        else()
            target_compile_options(plugin-smoke PRIVATE -m32)
            target_link_options(plugin-smoke PRIVATE -m32)
        endif()
    endif()
    add_dependencies(plugin-smoke ecco ecco_base ecco_angelscript asext)
    if(ECCO_BUILD_TCL)
        add_dependencies(plugin-smoke ecco_tcl)
        add_test(NAME plugin-smoke COMMAND plugin-smoke
            "$<TARGET_FILE:ecco>"
            "$<TARGET_FILE:ecco_base>"
            "$<TARGET_FILE:ecco_angelscript>"
            "$<TARGET_FILE:asext>"
            "${ECCO_TCL_STAGE_DIR}/runtime"
        )
    else()
        add_test(NAME plugin-smoke COMMAND plugin-smoke
            "$<TARGET_FILE:ecco>"
            "$<TARGET_FILE:ecco_base>"
            "$<TARGET_FILE:ecco_angelscript>"
            "$<TARGET_FILE:asext>"
        )
    endif()
endif()

include(cmake/FormatValidation.cmake)
