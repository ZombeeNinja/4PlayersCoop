# Building 4PlayersCoop v2.0.0 for Windows x64

For installation, use the compiled Windows ZIP from [GitHub Releases](https://github.com/vyksav/4PlayersCoop/releases) and the [player guide](README.md). This document covers the **v2.0.0** build targeting **VODKA v0.7.3** (`x86-64-v3`).

## Choose the source

- **Historical LARP releases.** For `v1.1.0` (LarpCity 1.2.4) or `v1.0.0`, use their respective [GitHub Releases](https://github.com/vyksav/4PlayersCoop/releases) and Corresponding Source archives.
- **Current checkout.** Start with the validation workflow below. It prepares pinned dependencies, applies and reverse-checks all patches, compiles the host/core/plugin, runs Rust and CTest suites, and creates a local validation pair.
- **Matching v2.0.0 Corresponding Source ZIP.** Follow the [offline rebuild](#rebuild-the-corresponding-source-without-network-access). This archive already includes prepared sources and vendored Rust dependencies.

## Toolchain and dependencies

Use a fresh x64 Developer PowerShell for VS 2022 with MSVC v143, MASM, Windows SDK 10.0.22621.0 (including DXC), CMake 3.24+, Git, Python 3.11+, and rustup with **Rust 1.98.1** (`x86_64-pc-windows-msvc`). Tested with toolset 14.42.34433, compiler 19.42.34435, and CMake 3.29.5. Use a stock toolchain environment without custom compiler wrappers or flags. No game installation is needed.

Ensure MSBuild, CTest, the SDK resource compiler, and the x64 compiler/assembler are on `PATH`. The build script locates DXC in the selected Windows SDK. Pinned source archives in `scripts/upstream.json` are:

- **VODKA v0.7.3** (`skuza-oss/vodka` `bd9b7c28d36625fc541f960445a4099ea6f001ff`), patched with `patches/vodka-v0.7.3-coop.patch`.
- **Core & SDK trees** (ScriptHook VI, MinHook, Dear ImGui, Zycore, Zydis) extracted from the pinned `4PlayersCoop-v1.1.0-Corresponding-Source.zip` archive, verified in reverse against `patches/minhook-coop.patch` and `patches/scripthook-vi-coop.patch`, and patched with `patches/shvi-idle-overlay.patch` and `patches/shvi-overlay-images.patch`.

See [third-party notices](THIRD_PARTY_NOTICES.md) for full credits and licenses.

## Validate a checkout

From the checkout root choose a **new** directory on a local drive. The process temporarily assigns a free drive letter to shorten paths. Keep the work directory outside the checkout or under ignored `probe/build/`.

~~~powershell
$work = Join-Path $PWD 'probe/build/validation'
python -B scripts/package-release.py --work $work
if ($LASTEXITCODE) { throw 'Validation failed' }
Get-Content "$work/dist/SHA256SUMS.txt"
~~~

Default runs use the working files on top of `HEAD` and label both ZIPs `v2.0.0-validation`. For offline builds add `--cache PATH` pointing to a directory containing `vodka-upstream.zip` and `4PlayersCoop-v1.1.0-Corresponding-Source.zip` and set `CARGO_HOME` to a populated Cargo cache. Changed archive bytes fail closed. Review upstream changes and `REVIEWED_DEPS_FINGERPRINT` in `scripts/stage.py` together before updating either.

The pipeline checks all patches in reverse, validates ScriptHook ABI 1.8, and locks all prepared dependencies by path and content. Cargo vendors the locked crates and compiles frozen with `-C target-cpu=x86-64-v3`, fat LTO, single codegen unit, path remapping, and a fresh home/target directory. CMake builds `shvi_core.dll` and `story_probe.asi` against the same patched SDK with disconnected FetchContent. Do not commit EXE, DLL, or ASI files.

## Rebuild the corresponding source without network access

Extract the entire `4PlayersCoop-v2.0.0-Corresponding-Source.zip` to a new directory. From its root verify its manifest, map an unused drive (example `Z:`), and run the same build and tests. Keep `.cargo/config.toml` and `source/vendor` intact.

~~~powershell
Get-Content SHA256SUMS.txt | ForEach-Object {
    if ($_ -notmatch '^([0-9a-f]{64})  (.+)$') { throw 'Invalid manifest' }
    if ((Get-FileHash -LiteralPath $Matches[2] -Algorithm SHA256).Hash -ne $Matches[1]) { throw $_ }
}
subst.exe Z: $PWD.Path
if ($LASTEXITCODE) { throw 'Choose a free drive' }
try {
    python -B Z:/scripts/build.py
    if ($LASTEXITCODE) { throw 'Build failed' }
} finally { subst.exe Z: /d }
$work = $PWD.Path
~~~

Outputs under the work directory are `rust/x86_64-pc-windows-msvc/release/vodka.exe` (packaged as `vodka-coop.exe`), `core/Release/shvi_core.dll`, and `plugin/Release/story_probe.asi`.

## Re-run existing regressions

From a completed build use the work path above. CTest runs the built C++ executables and Cargo runs the host unit tests (`gameinput::` and `first_person_fov::`):

~~~powershell
$drive = (Select-String -Path "$work/core/CMakeCache.txt" -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=([A-Za-z]:)/').Matches[0].Groups[1].Value
subst.exe $drive $work
if ($LASTEXITCODE) { throw 'Original drive unavailable' }
try {
    ctest --test-dir "$drive/plugin" -C Release -R '^coop_regression$' --no-tests=error --output-on-failure
    if ($LASTEXITCODE) { throw 'Co-op or input bridge failed' }
    ctest --test-dir "$drive/core" -C Release -R '^(shvi_tests|trainer_logic|overlay_warp_.*)$' --no-tests=error --output-on-failure
    if ($LASTEXITCODE) { throw 'Core, trainer or WARP failed' }
    cargo +1.98.1 test --frozen -p larp-hle --lib gameinput:: --manifest-path "$drive/source/vodka/Cargo.toml"
    if ($LASTEXITCODE) { throw 'Host gameinput tests failed' }
    cargo +1.98.1 test --frozen -p larp --bin vodka first_person_fov:: --manifest-path "$drive/source/vodka/Cargo.toml"
    if ($LASTEXITCODE) { throw 'Host camera reservation tests failed' }
} finally { subst.exe $drive /d }
~~~

The co-op executable includes `bridge_regression.cpp`. Each build checks all 14 CTest cases (including eleven WARP cases) plus the host Rust unit suites.

## Generate the release pair

For maintainers only, after review and integration. In a clean checkout, compare the full `HEAD` SHA with the approved revision before running the final command. Use a new work directory.

~~~powershell
$commit = git rev-parse HEAD
python -B scripts/package-release.py --work probe/build/final --final-commit $commit
if ($LASTEXITCODE) { throw 'Packaging failed' }
~~~

Final mode requires a clean `HEAD` strictly descended from `BASE` and reads files from Git objects. Inspect both `*.inventory.txt` files in `probe/build/final/dist/`.

| Archive | Additional contents |
| --- | --- |
| `4PlayersCoop-v2.0.0-Windows-x64.zip` | The freshly built `vodka-coop.exe`, `shvi_core.dll`, and `story_probe.asi` |
| `4PlayersCoop-v2.0.0-Corresponding-Source.zip` | Prepared source trees, patches, SDK, vendored Cargo dependencies, build and packaging scripts, tests, and input hashes |

## Verify correspondence and distribute

Each ZIP contains `SHA256SUMS.txt` for all other entries and the same `PROVENANCE.json`. The source ZIP's `BUILD-INPUTS.sha256` lists staged sources checked before and after compilation. For network distribution under GPLv3 section 6(d), provide the exact Corresponding-Source ZIP at the same location and at no extra charge for as long as the binaries are offered. Keep [license and attribution notices](THIRD_PARTY_NOTICES.md) intact. Packaging performs no publication.
