# `Ecco`: A complete Economy & Buy Menu Plugin <img align="right" src="./assets/logo.png" width="220" height="140" alt="Ecco" />

Ecco is a complete economy & buy menu plugin mainly aimed at Sven Co-op 5.x (Metamod 5:18). It lets servers define buy menu items and economy logic through TOML configurations and Tcl 9.1 scripts, with native C++ extensions (`base`, `angelscript`).

---

## 1. <a name='Install'></a>Install

Release archives are self-contained and bundle matching `metamod`, `asext` (with gamedata), `ecco`, the `base` and `angelscript` extensions, and the Tcl 9.1 runtime.

1. Download the archive for your platform from GitHub Releases or Actions (`ecco-windows-{x86,x64}-Release.zip` or `ecco-linux-{x86,x64}-Release.tar.gz`).
2. Copy the `build/addons/` directory into your Sven Co-op `svencoop/` game directory (and optionally copy `build/sven_scripts/EccoHelper.as` into your AngelScript scripts directory).
3. Merge the relevant lines from `addons/metamod/plugins.ini.example` into `addons/metamod/plugins.ini`:

```ini
; 32-bit (x86)
win32 addons/metamod/dlls/win32/asext.dll
win32 addons/metamod/dlls/win32/ecco.dll
lin32 addons/metamod/dlls/linux/asext.so
lin32 addons/metamod/dlls/linux/ecco.so

; 64-bit (x64, engines with GoldSrcExt)
win64 addons/metamod/dlls/win64/asext.dll
win64 addons/metamod/dlls/win64/ecco.dll
lin64 addons/metamod/dlls/linux64/asext.so
lin64 addons/metamod/dlls/linux64/ecco.so
```

4. Restart the server and enjoy your store :3

### Runtime directory layout

```text
addons/
├── metamod/
│   ├── dlls/
│   │   ├── win32/{metamod,asext,ecco}.dll
│   │   ├── win64/{metamod,asext,ecco}.dll
│   │   ├── linux/{metamod,asext,ecco}.so
│   │   └── linux64/{metamod,asext,ecco}.so
│   ├── gamedata/
│   │   ├── asext/
│   │   └── ecco/
│   └── plugins.ini.example
└── ecco/
    ├── Config.toml
    ├── lang/
    ├── scripts/
    ├── extensions/
    │   ├── win32/{base,angelscript}.dll
    │   ├── win64/{base,angelscript}.dll
    │   ├── linux/{base,angelscript}.so
    │   └── linux64/{base,angelscript}.so
    └── tcl/
        ├── lib/
        ├── win32/{tcl91,libtommath,zlib1}.dll, pkg/
        ├── win64/{tcl91,libtommath,zlib1}.dll, pkg/
        ├── linux/libtcl9.1.so
        └── linux64/libtcl9.1.so
```

> Legacy flat layouts (`addons/ecco/extensions/` and `addons/ecco/tcl/`) remain supported as runtime fallbacks when the per-architecture subdirectory is absent.

---

## 2. <a name='Build'></a>Build

Ecco uses CMake 3.21+ as its unified build system (aligned with [astemplate](https://github.com/metamod-svencoop/astemplate)) and targets Metamod 5:18 on Windows (MSVC Win32 / x64) and Linux (`i386` / `x86_64`).

```bash
git clone --recursive https://github.com/DrAbcOfficial/ecco.git
cd ecco
```

### Windows (MSVC Win32 / x64)

Prerequisites: Visual Studio 2022 (Desktop development with C++), CMake 3.21+, Python 3.8+.

```powershell
# 32-bit (x86)
cmake -S . -B build/x86/Release -A Win32
cmake --build build/x86/Release --config Release --parallel 4
ctest --test-dir build/x86/Release -C Release --output-on-failure
cmake --install build/x86/Release --config Release
python scripts/package.py --config Release --platform windows --arch x86

# 64-bit (x64)
cmake -S . -B build/x64/Release -A x64
cmake --build build/x64/Release --config Release --parallel 4
ctest --test-dir build/x64/Release -C Release --output-on-failure
cmake --install build/x64/Release --config Release
python scripts/package.py --config Release --platform windows --arch x64
```

### Linux (i386 / x86_64)

Prerequisites: `gcc-multilib`, `g++-multilib` (for x86), `make`, CMake 3.21+, Python 3.8+.

```bash
# 32-bit (x86)
cmake -S . -B build/x86/Release -DCMAKE_BUILD_TYPE=Release
cmake --build build/x86/Release --parallel 4
ctest --test-dir build/x86/Release --output-on-failure
cmake --install build/x86/Release
python3 scripts/package.py --config Release --platform linux --arch x86

# 64-bit (x64)
cmake -S . -B build/x64/Release -DCMAKE_BUILD_TYPE=Release -DMETAMOD_64BIT=ON
cmake --build build/x64/Release --parallel 4
ctest --test-dir build/x64/Release --output-on-failure
cmake --install build/x64/Release
python3 scripts/package.py --config Release --platform linux --arch x64
```

### Formatting

```bash
python3 -m pip install clang-format==23.1.3
cmake -S . -B build/format -DFORMAT_VALIDATION_ONLY=ON
cmake --build build/format --target format-check
```

---

# Yes, it works on Half-Life, but not very well

<img src="./assets/20250823-191047.jpg" width="1440" height="640"/>

<img src="./assets/20250823-191651.jpg" width="1440" height="640"/>

## 3. <a name='Config'></a>Configuration

The Ecco plugin uses TOML files for configuration. For detailed configuration instructions, please refer to the [TOML Configuration Guide](./wiki/toml-guide.md).

### 3.1 Configuration File Location

The configuration file is located at `addons/ecco/Config.toml`. You can modify the settings according to your needs.

### 3.2 Main Configuration Options

- **HUD Settings**: Control the display method and position of money
- **Path Settings**: Configure data storage location and file paths
- **Color Settings**: Customize money display colors
- **Buy Menu Settings**: Adjust buy menu behavior
- **Core Settings**: Configure game mechanics and language options

For detailed configuration instructions, please see the [TOML Configuration Guide](./wiki/toml-guide.md).

## 4. <a name='Script'></a>Script System

The Ecco plugin uses the Tcl scripting system to implement highly customizable game behaviors and buy menu items. By writing scripts, you can:

- Create custom buy menu items
- Implement special game mechanics
- Customize player behavior
- Add new game features

For detailed script writing instructions, please refer to the [Ecco Script Writing Guide](./wiki/script-guide.md).

### 4.1 Script File Location

Script files are located in the `addons/ecco/scripts/` directory and use the `.toml` script descriptor format.

### 4.2 Script System Features

- Uses Tcl 9.1 language, simple and easy to learn
- Rich API function library
- Automatically builds hierarchical buy menus
- Supports complex game logic

For detailed script writing instructions, please see the [Ecco Script Writing Guide](./wiki/script-guide.md).
