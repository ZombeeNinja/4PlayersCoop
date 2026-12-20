"""Build the prepared source tree and run the existing Windows x64 suites."""
import json
import os
from pathlib import Path
import shutil
from xml.etree import ElementTree
import subprocess
from hashlib import sha256

RUST = '+1.98.1'
TARGET = 'x86_64-pc-windows-msvc'
SDK = '10.0.22621.0'
HOST_BUILD = '4playerscoop-v2.1.0'
OUTPUTS = {
    'vodka-coop.exe': f'rust/{TARGET}/release/vodka.exe',
    'runtime/shvi/shvi_core.dll': 'plugin/shvi/Release/shvi_core.dll',
    'runtime/shvi/plugins/story_probe.asi': 'plugin/Release/story_probe.asi',
}


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def compile_all(root, host_build=None):
    host_build = host_build or HOST_BUILD
    src = root / 'source'
    if any((root / d).exists() for d in ('core', 'plugin', 'rust', 'empty-home')):
        raise SystemExit('Use a new build directory')
    os.environ['CARGO_HOME'] = str(root / 'empty-home')
    os.environ['CARGO_TARGET_DIR'] = str(root / 'rust')
    os.environ['CARGO_ENCODED_RUSTFLAGS'] = (
        '--remap-path-prefix=' + str(root) + '=/build/4playerscoop/\x1f-C\x1ftarget-cpu=x86-64-v3'
    )
    os.environ['CARGO_PROFILE_RELEASE_LTO'] = 'fat'
    os.environ['CARGO_PROFILE_RELEASE_CODEGEN_UNITS'] = '1'
    os.environ['VODKA_BUILD_ID'] = host_build
    os.environ.pop('RUSTFLAGS', None)
    os.environ['DXC'] = str(Path(os.environ['WindowsSdkDir']) / 'bin' / SDK / 'x64/dxc.exe')
    tools = {}
    if os.environ['WindowsSDKVersion'].strip('\\') != SDK:
        raise ValueError(f'Use Windows SDK {SDK}')
    for tool in ['cl', 'link', 'ml64', 'cmake', 'ctest', 'msbuild', 'DXC', 'rc']:
        path = Path(os.environ['DXC'] if tool == 'DXC' else shutil.which(tool))
        tools[tool] = sha256(path.read_bytes()).hexdigest()
    for tool in ['cargo', 'rustc']:
        tools[tool] = subprocess.check_output([tool, RUST, '-Vv'], text=True)
    tools['cmakeVersion'] = subprocess.check_output(['cmake', '--version'], text=True).splitlines()[0]
    tools['MSVC'] = os.environ['VCToolsVersion']
    tools['SDK'] = SDK
    (root / 'tools.json').write_text(json.dumps(tools, indent=2))
    vs = ['-G', 'Visual Studio 17 2022', '-A', 'x64', '-DCMAKE_SYSTEM_VERSION=' + SDK,
          '-T', 'v143']
    hook = src / 'scripthook-vi'
    run('cmake', '-S', hook, '-B', root / 'core', *vs, '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
        *(f'-DFETCHCONTENT_SOURCE_DIR_{d.upper()}={src / d}'
          for d in ('minhook', 'imgui', 'zycore', 'zydis')))
    run('cmake', '-S', root / 'probe', '-B', root / 'plugin', *vs,
        f'-DSHVI_SOURCE_DIR={hook}', '-DLARP_BUILD_SHVI_CAMERA_CORE=ON',
        '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
        *(f'-DFETCHCONTENT_SOURCE_DIR_{d.upper()}={src / d}'
          for d in ('minhook', 'imgui', 'zycore', 'zydis')))
    for folder, targets, pattern in [
        ('core', ['shvi_tests', 'shvi_trainer_tests', 'shvi_overlay_warp'],
         '^(shvi_tests|trainer_logic|overlay_warp_.*)$'),
        ('plugin', ['larp_camera_core', 'story_probe', 'coop_regression'], '^coop_regression$')
    ]:
        run('cmake', '--build', root / folder, '--config', 'Release', '--target', *targets)
        report = root / folder / 'results.xml'
        run('ctest', '--output-junit', report, '--test-dir', root / folder, '-C', 'Release', '-R', pattern,
            '--no-tests=error', '--output-on-failure')

        cases = ElementTree.parse(report).findall('testcase')
        if len(cases) != (13 if folder == 'core' else 1) or any(
                case.get('status') != 'run' or case.find('skipped') is not None for case in cases):
            raise ValueError(f'Incomplete test run: {report}')

    run('cargo', RUST, 'test', '--frozen', '-p', 'larp-hle', '--lib', 'gameinput::',
        cwd=src / 'vodka')
    run('cargo', RUST, 'test', '--frozen', '-p', 'larp', '--bin', 'vodka', 'first_person_fov::',
        cwd=src / 'vodka')
    run('cargo', RUST, 'build', '--frozen', '--release', '-p', 'larp', '--target', TARGET,
        cwd=src / 'vodka')
    host_bin = (root / OUTPUTS['vodka-coop.exe']).read_bytes()
    if f'VODKA-BUILD-ID:{host_build};'.encode() not in host_bin or b'VODKA-CPU:x86-64-v3;' not in host_bin:
        raise ValueError('VODKA host binary missing expected build or CPU markers')
    core_bin = (root / OUTPUTS['runtime/shvi/shvi_core.dll']).read_bytes()
    if b'coop perf:' not in core_bin or b'coop phone:' not in core_bin:
        raise ValueError('SHVI core binary missing idle overlay or phone bridge marker')


if __name__ == '__main__':
    compile_all(Path(__file__).absolute().parents[1])
