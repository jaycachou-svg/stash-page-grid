"""Build the x64 plugin and run its tests from an x64 MSVC developer prompt."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
SRC = ROOT
WORK = Path(os.environ.get("STASH_BUILD_DIR", ROOT / ".build")).resolve()
OUT = WORK / "out"

def dependency(name, required):
    path = Path(os.environ.get(name, "")).resolve()
    if not (path / required).is_file():
        sys.exit(f"Set {name} to the dependency root containing {required}")
    return path

SDK = dependency("PLUGIN_SDK", "include/D2RLPlugin/api.h")
GUI = dependency("IMGUI_DIR", "imgui.h")
MH = dependency("MINHOOK_DIR", "include/MinHook.h")
WORK.mkdir(parents=True, exist_ok=True)
OUT.mkdir(parents=True, exist_ok=True)
env = os.environ.copy()

COMMON = ["/nologo", "/MT", "/EHa", "/std:c++20", "/utf-8", "/Zc:__cplusplus",
          "/permissive-", "/O2", "/W4", "/guard:cf",
          *["/D" + x for x in ("WIN32_LEAN_AND_MEAN", "NOMINMAX", "UNICODE",
                               "_UNICODE", "_CRT_SECURE_NO_WARNINGS")],
          "/I" + str(SRC / "src"), "/I" + str(SDK / "include"),
          "/I" + str(GUI), "/I" + str(GUI / "backends"),
          "/I" + str(MH / "include"), "/I" + str(SRC / "src/standalone"),
          "/DMAPSENSE_ENABLE_GPU_DIAGNOSTICS=0", "/Gy", "/Gw"]

LIBS = ["user32.lib", "imm32.lib", "ole32.lib", "windowscodecs.lib", "gdi32.lib",
        "advapi32.lib", "dxgi.lib", "d3d12.lib", "d3dcompiler.lib", "dwmapi.lib",
        "comctl32.lib", "shell32.lib", "crypt32.lib", "bcrypt.lib", "version.lib"]

CL = "cl.exe"
RC = "rc.exe"
LINK = "link.exe"


def run(args, name):
    p = subprocess.run(args, env=env, cwd=WORK,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (WORK / (name + ".log")).write_bytes(p.stdout)
    if p.returncode:
        print("Build step failed:", name)
        print(p.stdout.decode(errors="replace")[-3000:])
        sys.exit(1)


objects = []

# Compile ImGui with the same options as the plugin.
for n in ("imgui", "imgui_draw", "imgui_tables", "imgui_widgets"):
    obj = WORK / (n + ".obj")
    run([CL, *COMMON, "/c", str(GUI / (n + ".cpp")), "/Fo" + str(obj)], n)
    objects.append(str(obj))

for n in ("plugin", "native", "native_direct", "stash_texture_overlay",
          "material_deposit", "material_deposit_native", "stash_early_draw"):
    obj = WORK / (n + ".obj")
    run([CL, *COMMON, "/c", str(SRC / "src" / (n + ".cpp")), "/Fo" + str(obj)], n)
    objects.append(str(obj))

extra = [*(SRC / "src/standalone" / n for n in
           ("d3d12_imgui_host.cpp", "d3d12_gpu_diagnostics.cpp",
            "automap_sprite_package.cpp", "ui_localization.cpp",
            "localized_fonts.cpp")),
         *(GUI / "backends" / n for n in
           ("imgui_impl_dx12.cpp", "imgui_impl_win32.cpp")),
         *(MH / "src" / n for n in
           ("buffer.c", "hook.c", "trampoline.c", "hde/hde64.c"))]
for source in extra:
    obj = WORK / (source.stem + ".obj")
    run([CL, *COMMON, "/c", str(source), "/Fo" + str(obj)], source.stem)
    objects.append(str(obj))

# Embed resources.
import shutil
shutil.copy2(ROOT / "stash-page-grid.toml", WORK / "default.toml")
shutil.copy2(SRC / "assets/stash_atlas.png", WORK / "skin_atlas.png")
shutil.copy2(SRC / "assets/iron_material.png", WORK / "iron_material.png")
shutil.copy2(SRC / "assets/search_beam.png", WORK / "search_beam.png")
shutil.copy2(SRC / "assets/darkred_ultra.png", WORK / "darkred_ultra.png")
shutil.copy2(SRC / "assets/deposit-button.sprite", WORK / "deposit-button.sprite")
shutil.copy2(SRC / "assets/deposit-button.lowend.sprite", WORK / "deposit-button.lowend.sprite")
(WORK / "plugin.rc").write_text(
    (SRC / "src/version.rc").read_text(encoding="utf-8")
    + '\nD2RL_PLUGIN_CONFIG_RESOURCE_ID RCDATA "default.toml"\n'
      '2001 RCDATA "iron_material.png"\n'
      '2003 RCDATA "skin_atlas.png"\n'
      '2011 RCDATA "deposit-button.sprite"\n'
      '2012 RCDATA "deposit-button.lowend.sprite"\n'
      '2013 RCDATA "search_beam.png"\n'
      '2014 RCDATA "darkred_ultra.png"\n',
    encoding="utf-8")
rc_sdk = WORK / "rc-sdk" / "D2RLPlugin"
rc_sdk.mkdir(parents=True, exist_ok=True)
for header in ("resource.h", "version.h"):
    shutil.copy2(SDK / "include" / "D2RLPlugin" / header, rc_sdk / header)
run([RC, "/nologo", "/Irc-sdk",
     "/foplugin.res", "plugin.rc"], "rc")

dll = OUT / "stash-page-grid.dll"
run([LINK, "/NOLOGO", "/DLL", "/MACHINE:X64", "/guard:cf", "/Brepro",
     "/OPT:REF", "/OPT:ICF", "/OUT:" + str(dll),
     "/IMPLIB:" + str(WORK / "stash-page-grid.lib"), *objects,
     str(WORK / "plugin.res"), *LIBS], "link")

print("Built DLL:", dll, dll.stat().st_size, "bytes")

# Run the parser and layout regression suites.
for suite in ("unit_tests", "grid_tests"):
    executable = WORK / f"{suite}.exe"
    run([CL, *COMMON, str(SRC / "tests" / f"{suite}.cpp"), str(WORK / "native.obj"),
         "/Fe" + str(executable), "/link", "user32.lib", "imm32.lib"], f"{suite}-build")
    run([str(executable)], suite)
    print(f"PASS: {suite}")
