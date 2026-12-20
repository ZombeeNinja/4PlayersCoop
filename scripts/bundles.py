"""Explicit package inventories and byte verification."""
from hashlib import sha256
import json
from pathlib import Path
import tomllib
from zipfile import ZipFile, ZIP_DEFLATED

from build import OUTPUTS
from stage import digest

COMMON = """Play-Coop.cmd README.md CONTROLS.md BUILD.md CONTRIBUTING.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.md
scripts/launch-coop.ps1 runtime/shvi/coop.ini runtime/shvi/natives/1794606036.json
docs/GTAVI-Coop-Image1.jpg docs/GTAVI-Coop-Image2.jpg docs/GTAVI-Coop-Image3.jpg
docs/GTAVI-Coop-Image4.jpg docs/GTAVI-Coop-Image5.jpg docs/GTAVI-Coop-Image6.jpg""".split()
COMMON += [f'runtime/shvi/coop_icons/{name}.tga' for name in
           '''unarmed pistol smg rifle shotgun mg sniper melee thrown heavy other
           ak_rifle anti_materiel bat belt_fed bullpup_rifle bullpup_smg classic_rifle cleaver
           compact_pistol double_barrel drum_shotgun flash_grenade grenade_launcher hammer heavy_pistol hunting_rifle
           knuckles machete machine_pistol marksman_rifle molotov pipe pool_cue revolver
           sawed_off spade sticky_bomb submachine_gun switchblade tactical_shotgun wrench'''.split()]
COMMON += ['licenses/' + name for name in """
D3D12MA-MIT.txt D3D12MA-NOTICES.txt Dear-ImGui-MIT.txt Dear-ImGui-stb-NOTICES.txt
LARP-GPL-3.0.txt VODKA-GPL-3.0.txt libdeflate-1.27-MIT.txt Opus-1.5.2-BSD-3-Clause.txt
MinHook-BSD-2-Clause.txt NIS-MIT.txt NativeDB-CC-BY-4.0.txt NativeDB-README.md
ProggyClean-MIT.txt ProggyForever-MIT.txt Rust-1.98.1-COPYRIGHT-library.html
ScriptHook-VI-GPL-3.0.txt Zycore-MIT.txt Zydis-MIT.txt""".split()]
SUPPLEMENTS = {
    'iced-x86-1.22.0': '93a47598376fd3f276b631e75149340087153c6ff1635a53c5790249e9124e2d',
    'valuable-0.1.1': 'ed60d479b8fd1f64e9cbc3de449a16a53ac1b3d1b6aeb9bf9d190a8e93061b44',
}
COMMON += [f'licenses/{name}-MIT.txt' for name in SUPPLEMENTS]
PREFIXES = ('LICENSE', 'LICENCE', 'NOTICE', 'COPYRIGHT', 'COPYING', 'UNLICENSE')


def notices(root, files, inputs):
    packages = tomllib.loads((root / 'source/vodka/Cargo.lock').read_text('utf8'))['package']
    result = {}
    index = ['# Locked Rust sources (including optional and build dependencies)', '',
             '| Crate | Terms | SHA-256 of crate |', '| --- | --- | --- |']
    for pkg in packages:
        if 'source' not in pkg:
            continue
        crate = f"{pkg['name']}-{pkg['version']}"
        prefix = f'source/vendor/{crate}/'
        meta = tomllib.loads((root / prefix / 'Cargo.toml').read_text('utf8'))['package']
        index.append(f"| {crate} | {meta['license']} | {pkg['checksum']} |")
        texts = {name[len(prefix):]: root / name for name in inputs
                 if name.startswith(prefix) and Path(name).name.upper().startswith(PREFIXES)}
        if crate in SUPPLEMENTS:
            text = files[f'licenses/{crate}-MIT.txt']
            if sha256(text).hexdigest() != SUPPLEMENTS[crate]:
                raise ValueError(f'Invalid MIT notice: {crate}')
            texts['LICENSE-MIT'] = text
        if not texts:
            raise ValueError(f'Missing notices: {crate}')
        for name, content in texts.items():
            result[f'licenses/rust/{crate}/{name}'] = content
    result['licenses/rust/INDEX.md'] = ('\n'.join(index) + '\n').encode()
    return result


def sums(hashes):
    return ''.join(f'{value}  {name}\n' for name, value in sorted(hashes.items())).encode()


def archive(path, entries, expected):
    hashes = {}
    for name, data in entries.items():
        hashes[name] = digest(data) if isinstance(data, Path) else sha256(data).hexdigest()
        if not name or name.startswith('/') or '..' in name.split('/') or '\\' in name or ':' in name:
            raise ValueError(name)
    if any(hashes.get(k) != v for k, v in expected.items()):
        raise ValueError('Build inputs or outputs changed before packaging')
    entries['SHA256SUMS.txt'] = sums(hashes)
    hashes['SHA256SUMS.txt'] = sha256(entries['SHA256SUMS.txt']).hexdigest()
    with ZipFile(path, 'x', compression=ZIP_DEFLATED, compresslevel=6) as z:
        for name, data in sorted(entries.items()):
            if isinstance(data, Path):
                z.write(data, name)
            else:
                z.writestr(name, data)
    with ZipFile(path) as z:
        if sorted(z.namelist()) != sorted(hashes) or len(set(k.casefold() for k in hashes)) != len(hashes):
            raise ValueError(f'Invalid inventory: {path}')
        for name, value in hashes.items():
            if sha256(z.read(name)).hexdigest() != value:
                raise ValueError(name)
    path.with_suffix('.inventory.txt').write_bytes(sums(hashes))
    print(path.name, len(hashes))


def package(root, files, inputs, info):
    pending = root / 'pending'
    pending.mkdir()
    stem = '4PlayersCoop-' + info['version']
    source = pending / (stem + '-Corresponding-Source.zip')
    windows = pending / (stem + '-Windows-x64.zip')
    common = {k: files[k] for k in COMMON}
    native = 'runtime/shvi/natives/1794606036.json'
    original = root / 'source/scripthook-vi/nativedb/db/1794606036/native_table_full.json'
    if common[native].replace(b'\r\n', b'\n') != original.read_bytes():
        raise ValueError('NativeDB differs from upstream')
    common[native] = original
    common.update(notices(root, files, inputs))
    info['correspondingSource'] = source.name
    common['PROVENANCE.json'] = json.dumps(info, sort_keys=True, indent=2).encode()
    binaries = {}
    for name, path in OUTPUTS.items():
        data = (root / path).read_bytes()
        offset = int.from_bytes(data[60:64], 'little')
        if data[:2] != b'MZ' or data[offset:offset+6] != b'PE\0\0\x64\x86':
            raise ValueError(f'Expected x64 PE: {name}')
        home = str(Path.home()).lower()
        if any(path.encode(encoding) in data.lower() for path in (home, home.replace('\\', '/'))
               for encoding in ('utf8', 'utf-16le')):
            raise ValueError(f'Private build path in {name}')
        binaries[name] = data
    sources = {k: root / k for k in inputs}
    for script in ('scripts/package-release.py', 'scripts/bundles.py'):
        sources[script] = files[script]
    sources['BUILD-INPUTS.sha256'] = sums(inputs)
    archive(source, {**common, **sources}, inputs)
    archive(windows, {**common, **binaries}, info['binaries'])
    (pending / 'PROVENANCE.json').write_bytes(common['PROVENANCE.json'])
    manifest = sums({p.name: digest(p) for p in pending.iterdir()})
    (pending / 'SHA256SUMS.txt').write_bytes(manifest)
    pending.rename(root / 'dist')
    print(manifest.decode())
