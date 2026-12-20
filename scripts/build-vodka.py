"""Build the experimental Windows host from a pinned local VODKA checkout."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
REV = "bd9b7c28d36625fc541f960445a4099ea6f001ff"
RELEASE = "7ce334bee66ffcace2891b890b36960861c4e4b0"
ZIP_SHA = "d0de64e46e6bf94604fb63b93d0cbfb317afed0f3459c5cfbc023a9eb6982220"
HOST_BUILD = "4playerscoop-v2.0.0"
TARGET = "x86_64-pc-windows-msvc"
SOURCE_SHA = "ec066c88432460f7bdad643d4012c275e16d980a36bfcebdeb80ce75ab67ff91"
CORE_PATCHES = ["patches/shvi-idle-overlay.patch", "patches/shvi-overlay-images.patch"]
PATCHES = ["patches/vodka-v0.7.3-coop.patch"]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def prepare(repo, host):
    host.mkdir(parents=True)
    archive = host.with_suffix(".zip")
    subprocess.run(["git", "-c", "safe.directory=" + repo.resolve().as_posix(),
                    "-C", repo, "archive", "--format=zip", "-o", archive, REV], check=True)
    with zipfile.ZipFile(archive) as z:
        z.extractall(host)
    # Apply from the product root so Git cannot skip paths in an ignored subdirectory.
    apply = ["git", "apply", "--directory=" + host.relative_to(ROOT).as_posix()]
    subprocess.run(apply + [PATCHES[0]], cwd=ROOT, check=True)


def prepare_core(archive, work):
    if digest(archive) != SOURCE_SHA:
        raise ValueError("Expected the v1.1.0 Corresponding Source ZIP")
    work.mkdir(parents=True)
    names = ("scripthook-vi", "minhook", "imgui", "zycore", "zydis")
    prefixes = tuple("source/" + name + "/" for name in names)
    with zipfile.ZipFile(archive) as z:
        for name in z.namelist():
            if name.startswith(prefixes):
                z.extract(name, work)
    hook = work / "source/scripthook-vi"
    subprocess.run(["git", "apply", "--directory=" + hook.relative_to(ROOT).as_posix(),
                    *CORE_PATCHES], cwd=ROOT, check=True)
    return hook


def build_core(archive, work):
    hook = prepare_core(archive, work)
    out = work / "core"
    deps = [f"-DFETCHCONTENT_SOURCE_DIR_{dep.upper()}={work / 'source' / dep}"
            for dep in ("minhook", "imgui", "zycore", "zydis")]
    subprocess.run(["cmake", "-S", hook, "-B", out, "-G", "Visual Studio 17 2022",
                    "-A", "x64", "-T", "v143", "-DCMAKE_SYSTEM_VERSION=10.0.22621.0",
                    "-DFETCHCONTENT_FULLY_DISCONNECTED=ON", *deps], check=True)
    subprocess.run(["cmake", "--build", out, "--config", "Release", "--target", "shvi_core",
                    "shvi_tests", "shvi_trainer_tests", "shvi_overlay_warp"], check=True)
    subprocess.run(["ctest", "--test-dir", out, "-C", "Release", "--no-tests=error",
                    "--output-on-failure", "-R", "^(shvi_tests|trainer_logic|overlay_warp_.*)$"], check=True)
    return out / "Release/shvi_core.dll"


def build_host(host):
    env = dict(os.environ, RUSTFLAGS="-C target-cpu=x86-64-v3", CARGO_PROFILE_RELEASE_LTO="fat",
               CARGO_PROFILE_RELEASE_CODEGEN_UNITS="1", VODKA_BUILD_ID=HOST_BUILD,
               CARGO_TARGET_DIR=str(host / "target"))
    env.pop("CARGO_ENCODED_RUSTFLAGS", None)
    subprocess.run(["cargo", "build", "--locked", "--release", "-p", "larp", "--target", TARGET],
                   cwd=host, env=env, check=True)


def build_plugin(hook, out):
    subprocess.run(["cmake", "-S", ROOT / "probe", "-B", out, "-G", "Visual Studio 17 2022",
                    "-A", "x64", "-T", "v143", "-DCMAKE_SYSTEM_VERSION=10.0.22621.0",
                    f"-DSHVI_SOURCE_DIR={hook}"], check=True)
    subprocess.run(["cmake", "--build", out, "--config", "Release", "--target",
                    "story_probe", "coop_regression"], check=True)
    subprocess.run(["ctest", "--test-dir", out, "-C", "Release", "--no-tests=error",
                    "--output-on-failure"], check=True)
    return out / "Release/story_probe.asi"


def stage(host, release, portable, core, plugin):
    if digest(release) != ZIP_SHA:
        raise ValueError("Expected the official v1.1.0 Windows x64 ZIP")
    if not (portable / "vodka-portable.txt").is_file():
        raise ValueError("Expected a portable test directory")
    exe = host / "target" / TARGET / "release/vodka.exe"
    if not exe.is_file():
        raise FileNotFoundError(exe)
    binary = exe.read_bytes()
    if f"VODKA-BUILD-ID:{HOST_BUILD};".encode() not in binary:
        raise ValueError(f"Expected host build {HOST_BUILD}")
    if b"VODKA-CPU:x86-64-v3;" not in binary or b"coop perf:" not in core.read_bytes():
        raise ValueError("Expected the v3 host and instrumented local core")
    deployed = portable / "vodka-coop.exe"
    runtime = portable / "coop-runtime"
    if deployed.exists() or runtime.exists():
        raise FileExistsError("Keep previous builds separate. Choose a fresh test destination.")
    runtime.mkdir()
    with zipfile.ZipFile(release) as z:
        for name in ["coop.ini", "natives/1794606036.json"]:
            dest = runtime / "shvi" / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            dest.write_bytes(z.read("runtime/shvi/" + name))
    shutil.copytree(ROOT / "runtime/shvi/coop_icons", runtime / "shvi/coop_icons")
    (runtime / "shvi/plugins").mkdir()
    shutil.copyfile(plugin, runtime / "shvi/plugins/story_probe.asi")
    shutil.copyfile(core, runtime / "shvi/shvi_core.dll")
    shutil.copyfile(exe, deployed)
    files = [deployed, runtime / "shvi/shvi_core.dll", runtime / "shvi/plugins/story_probe.asi",
             runtime / "shvi/natives/1794606036.json"]
    manifest = dict(vodka=REV, coop=RELEASE, pluginBuild="v2.0.0", abi="1.8", windowsZip=ZIP_SHA, sourceZip=SOURCE_SHA,
                    input="native HID + XInput", hostBuild=HOST_BUILD,
                    patches={p: digest(ROOT / p) for p in [*PATCHES, *CORE_PATCHES]},
                    files={p.relative_to(portable).as_posix(): digest(p) for p in files})
    (runtime / "local.json").write_text(json.dumps(manifest, indent=2), encoding="utf8")
    for name in ["Play-VODKA-Control.cmd", "Play-VODKA-Coop.cmd", "launch-vodka.ps1"]:
        shutil.copyfile(ROOT / "scripts" / name, portable / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("release", type=Path)
    parser.add_argument("portable", type=Path)
    args = parser.parse_args()
    host = ROOT / "probe/build/vodka-local"
    prepare(args.repo, host)
    build_host(host)
    subprocess.run(["cargo", "test", "--locked", "-p", "larp", "--bin", "vodka",
                    "first_person_fov::"], cwd=host, check=True)
    source = args.release.with_name("4PlayersCoop-v1.1.0-Corresponding-Source.zip")
    core = build_core(source, ROOT / "probe/build/vodka-core")
    subprocess.run(["cargo", "test", "--locked", "-p", "larp-hle", "--lib", "gameinput::"],
                   cwd=host, check=True)
    plugin = build_plugin(ROOT / "probe/build/vodka-core/source/scripthook-vi",
                          ROOT / "probe/build/vodka-plugin")
    stage(host, args.release, args.portable, core, plugin)
