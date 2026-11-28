"""Build bundled Tcl 9.1 runtime out-of-tree without modifying thirdparty/tcl."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile


def arch_subdir(platform, arch):
    if platform == "windows":
        return "win64" if arch == "x64" else "win32"
    return "linux64" if arch == "x64" else "linux"


def git_head(path):
    result = subprocess.run(
        ["git", "-C", str(path), "rev-parse", "HEAD"],
        check=False,
        capture_output=True,
        text=True,
    )
    return result.stdout.strip() if result.returncode == 0 else "unknown"


def expected_runtime_files(runtime_dir, platform, arch):
    sub = runtime_dir / arch_subdir(platform, arch)
    files = [runtime_dir / "lib" / "init.tcl"]
    if platform == "windows":
        files += [
            sub / "tcl91.dll",
            sub / "libtommath.dll",
            sub / "zlib1.dll",
            sub / "pkg" / "registry1.4" / "pkgIndex.tcl",
            sub / "pkg" / "dde1.5" / "pkgIndex.tcl",
        ]
    else:
        files += [sub / "libtcl9.1.so"]
    return files


def is_up_to_date(stage_dir, stamp):
    stamp_file = stage_dir / ".tcl-stamp.json"
    if not stamp_file.is_file():
        return False
    try:
        current = json.loads(stamp_file.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return False
    if current != stamp:
        return False
    runtime_dir = stage_dir / "runtime"
    return all(path.is_file() for path in expected_runtime_files(runtime_dir, stamp["platform"], stamp["arch"]))


def copy_tcl_source(source, dst):
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(
        source,
        dst,
        ignore=shutil.ignore_patterns(".git", ".github", "__pycache__"),
    )


def extract_tcl_library(search_dirs, lib_dest):
    zips = []
    for directory in search_dirs:
        if directory.is_dir():
            zips.extend(sorted(directory.glob("libtcl9*.zip")))
    if not zips:
        searched = ", ".join(str(d) for d in search_dirs)
        raise FileNotFoundError(f"Could not find libtcl9*.zip in: {searched}")
    if lib_dest.exists():
        shutil.rmtree(lib_dest)
    lib_dest.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(zips[0], "r") as archive:
        for info in archive.infolist():
            if info.is_dir():
                continue
            parts = Path(info.filename).parts
            if parts and parts[0] == "tcl_library":
                rel = Path(*parts[1:])
            else:
                rel = Path(*parts)
            target = lib_dest / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(info, "r") as src_stream, open(target, "wb") as dst_stream:
                shutil.copyfileobj(src_stream, dst_stream)
    if not (lib_dest / "init.tcl").is_file():
        raise FileNotFoundError(f"Extracted Tcl library is missing init.tcl: {lib_dest}")


def find_msvc_vcvars(arch):
    candidates = [
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe",
        Path(os.environ.get("ProgramFiles", r"C:\Program Files"))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe",
    ]
    vswhere = next((p for p in candidates if p.is_file()), None)
    if not vswhere:
        raise RuntimeError("Could not locate vswhere.exe to initialize MSVC build environment for Tcl.")
    result = subprocess.run(
        [
            str(vswhere),
            "-latest",
            "-products",
            "*",
            "-requires",
            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
            "-property",
            "installationPath",
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    install_path = result.stdout.strip()
    if not install_path:
        raise RuntimeError("vswhere did not report a Visual Studio installation with C++ tools.")
    script = "vcvars64.bat" if arch == "x64" else "vcvarsamd64_x86.bat"
    vcvars = Path(install_path) / "VC" / "Auxiliary" / "Build" / script
    if not vcvars.is_file():
        raise FileNotFoundError(f"Missing MSVC environment script: {vcvars}")
    return vcvars


def build_windows(src_copy, work_dir, install_prefix, stage_dir, arch):
    machine = "AMD64" if arch == "x64" else "IX86"
    out_dir = work_dir / "out"
    tmp_dir = work_dir / "tmp"
    out_dir.mkdir(parents=True, exist_ok=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)
    if install_prefix.exists():
        shutil.rmtree(install_prefix)
    install_prefix.mkdir(parents=True, exist_ok=True)

    win_dir = src_copy / "win"
    common = [
        f"MACHINE={machine}",
        f"OUT_DIR={out_dir}",
        f"TMP_DIR={tmp_dir}",
        f"INSTALLDIR={install_prefix}",
    ]
    nmake_build = ["nmake", "-nologo", "-f", "makefile.vc", "release", *common]
    nmake_install = ["nmake", "-nologo", "-f", "makefile.vc", "install", *common]

    expected_tgt = "x64" if arch == "x64" else "x86"
    current_tgt = os.environ.get("VSCMD_ARG_TGT_ARCH", "").lower()
    env = os.environ.copy()
    env.pop("NoDefaultCurrentDirectoryInExePath", None)
    env["PATH"] = str(win_dir) + os.pathsep + env.get("PATH", "")

    if shutil.which("nmake") and shutil.which("cl") and current_tgt == expected_tgt:
        subprocess.run(nmake_build, cwd=win_dir, env=env, check=True)
        subprocess.run(nmake_install, cwd=win_dir, env=env, check=True)
    else:
        vcvars = find_msvc_vcvars(arch)
        bat_path = work_dir / "build_tcl.cmd"
        bat_lines = [
            "@echo off",
            "set NoDefaultCurrentDirectoryInExePath=",
            f'call "{vcvars}" || exit /b 1',
            f'cd /d "{win_dir}" || exit /b 1',
            f'set "PATH={win_dir};%PATH%"',
            subprocess.list2cmdline(nmake_build) + " || exit /b 1",
            subprocess.list2cmdline(nmake_install) + " || exit /b 1",
        ]
        bat_path.write_text("\r\n".join(bat_lines) + "\r\n", encoding="utf-8")
        subprocess.run(["cmd.exe", "/d", "/c", str(bat_path)], env=env, check=True)

    runtime_dir = stage_dir / "runtime"
    if runtime_dir.exists():
        shutil.rmtree(runtime_dir)
    arch_dir = runtime_dir / arch_subdir("windows", arch)
    arch_dir.mkdir(parents=True, exist_ok=True)
    for dll in ("tcl91.dll", "libtommath.dll", "zlib1.dll"):
        shutil.copy2(install_prefix / "bin" / dll, arch_dir / dll)

    pkg_dir = arch_dir / "pkg"
    pkg_dir.mkdir(parents=True, exist_ok=True)
    for pkg_name in ("registry1.4", "dde1.5"):
        src_pkg = install_prefix / "lib" / pkg_name
        if not src_pkg.is_dir():
            raise FileNotFoundError(f"Missing installed Tcl package directory: {src_pkg}")
        shutil.copytree(
            src_pkg,
            pkg_dir / pkg_name,
            ignore=shutil.ignore_patterns("*.lib"),
        )

    extract_tcl_library([install_prefix / "lib", out_dir], runtime_dir / "lib")


def build_linux(src_copy, work_dir, install_prefix, stage_dir, arch):
    generic = src_copy / "generic"
    for generated in ("tclStubInit.c", "tclOOStubInit.c", "tclOOScript.h"):
        path = generic / generated
        if path.exists():
            os.utime(path, None)

    build_dir = work_dir / "unix-build"
    if build_dir.exists():
        shutil.rmtree(build_dir)
    build_dir.mkdir(parents=True, exist_ok=True)
    if install_prefix.exists():
        shutil.rmtree(install_prefix)
    install_prefix.mkdir(parents=True, exist_ok=True)

    configure = src_copy / "unix" / "configure"
    os.chmod(configure, configure.stat().st_mode | 0o111)
    env = os.environ.copy()
    if arch == "x86":
        flags = "-m32"
        arch_arg = "--disable-64bit"
    else:
        flags = "-m64"
        arch_arg = "--enable-64bit"

    subprocess.run(
        [
            str(configure),
            f"CFLAGS={flags}",
            f"CPPFLAGS={flags}",
            f"LDFLAGS={flags}",
            arch_arg,
            "--enable-shared",
            f"--prefix={install_prefix}",
        ],
        cwd=build_dir,
        env=env,
        check=True,
    )
    jobs = str(max(1, min(os.cpu_count() or 4, 8)))
    subprocess.run(["make", f"-j{jobs}", "all"], cwd=build_dir, env=env, check=True)
    subprocess.run(["make", "install"], cwd=build_dir, env=env, check=True)

    runtime_dir = stage_dir / "runtime"
    if runtime_dir.exists():
        shutil.rmtree(runtime_dir)
    arch_dir = runtime_dir / arch_subdir("linux", arch)
    arch_dir.mkdir(parents=True, exist_ok=True)
    so_path = install_prefix / "lib" / "libtcl9.1.so"
    shutil.copy2(so_path.resolve(), arch_dir / "libtcl9.1.so")
    extract_tcl_library([install_prefix / "lib", build_dir], runtime_dir / "lib")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--stage-dir", type=Path, required=True)
    parser.add_argument("--arch", choices=["x86", "x64"], default="x86")
    parser.add_argument("--config", default="Release")
    args = parser.parse_args()

    platform = "windows" if os.name == "nt" else "linux"
    source = args.source.resolve()
    work_dir = args.work_dir.resolve()
    stage_dir = args.stage_dir.resolve()
    install_prefix = work_dir / "install"

    stamp = {
        "tcl_sha": git_head(source),
        "platform": platform,
        "arch": args.arch,
        "script_version": 1,
    }
    if is_up_to_date(stage_dir, stamp):
        print(f"Tcl 9.1 runtime already staged at {stage_dir / 'runtime'}")
        return

    src_copy = work_dir / "src"
    copy_tcl_source(source, src_copy)
    if platform == "windows":
        build_windows(src_copy, work_dir, install_prefix, stage_dir, args.arch)
    else:
        build_linux(src_copy, work_dir, install_prefix, stage_dir, args.arch)

    (stage_dir / ".tcl-stamp.json").write_text(
        json.dumps(stamp, indent=2) + "\n", encoding="utf-8"
    )
    print(f"Staged Tcl 9.1 runtime at {stage_dir / 'runtime'}")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
