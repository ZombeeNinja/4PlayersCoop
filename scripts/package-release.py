"""Build, test and verify a matched pair. Never accept prebuilt binaries."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import platform
import string
import subprocess

from build import run, OUTPUTS
from stage import stage, fingerprint, BUILD_FILES
from bundles import package, COMMON

ROOT = Path(__file__).resolve().parents[1]
BASE = '04fd01d7a0843f5b096b6da3a7855ae5457ade60'


def git(*args):
    return subprocess.check_output(['git', *args], cwd=ROOT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--cache', type=Path, help='Offline directory with pinned upstream ZIPs')
    parser.add_argument('--final-commit', help='Full SHA of the clean documentation-integrated HEAD')
    parser.add_argument('--label', default='v2.1.0', help='Release version label (e.g. v2.1.0)')
    args = parser.parse_args()
    head = git('rev-parse', 'HEAD').decode().strip()
    git('merge-base', '--is-ancestor', BASE, head)
    if args.final_commit:
        if head != args.final_commit or head == BASE or git('status', '--porcelain'):
            parser.error('Final packaging requires the exact clean integrated HEAD')
        label = args.label
    else:
        label = f'{args.label}-validation'
    files = {}
    for name in COMMON + BUILD_FILES + ['scripts/package-release.py', 'scripts/bundles.py']:
        if args.final_commit:
            files[name] = git('show', f'{head}:{name}')
        else:
            files[name] = (ROOT / name).read_bytes()
    if args.final_commit and any(name in git('ls-files').decode().splitlines() for name in
                                 ('vodka-coop.exe', 'larp-coop.exe', 'bin/larp-coop.exe', *list(OUTPUTS)[1:])):
        parser.error('Remove tracked release binaries')
    work = args.work.resolve()
    drive = next(letter + ':' for letter in reversed(string.ascii_uppercase[3:])
                 if not Path(letter + '/').exists())
    work.mkdir(parents=True, exist_ok=False)
    run('subst.exe', drive, work)
    try:
        root = Path(drive + '/')
        inputs, outputs = stage(root, args.cache and args.cache.resolve(), files.__getitem__,
                                host_build=f'4playerscoop-{label}')
        info = dict(version=label, head=head, final=bool(args.final_commit), abi='1.8',
                    builtUTC=datetime.now(timezone.utc).isoformat(), binaries=outputs,
                    buildInputsSHA256=fingerprint(inputs), upstream=json.loads(files['scripts/upstream.json']),
                    tools=json.loads((root / 'tools.json').read_text()),
                    python=platform.python_version(), git=git('--version').decode().strip())
        package(root, files, inputs, info)
    finally:
        run('subst.exe', drive, '/d')
    print(work / 'dist')


if __name__ == '__main__':
    main()
