"""Build/run the Qt-free updater tests from an x64 MSVC developer shell.

This fast check covers real processes, tokens and native UI. It complements
full application CI and real signed-package upgrade acceptance.
"""
import argparse
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
COMMON = [
    'src/updater/startupcheck_win.cpp', 'src/updater/processidentity_win.cpp',
    'src/updater/installationactivity_win.cpp', 'src/updater/installlock_win.cpp',
    'src/updater/localchannel_win.cpp', 'src/updater/handoffprotocol.cpp',
    'src/updater/bootstrap_win.cpp', 'src/updater/runtimecopy_win.cpp',
    'src/update/src/stablepackage_win.cpp', 'src/updater/coordinator.cpp',
    'src/updater/relay.cpp', 'src/updater/txengine_win.cpp',
    'src/updater/txjournal_win.cpp', 'src/updater/updateprogress_win.cpp',
]
TARGETS = {
    'ZzLoggUpdate': 'src/updater/main.cpp',
    'ZzLoggUpdateTx': 'src/updater/txengine_main.cpp',
    'zzlogg_updater_handofffixture_test': 'tests/updater/handofffixture.cpp',
    'zzlogg_updater_relayfixture': 'tests/updater/relayfixture.cpp',
    'coordinator': 'tests/updater/coordinatortest.cpp',
    'relay': 'tests/updater/relaytest.cpp',
    'txengine': 'tests/updater/txenginetest.cpp',
    'progress': 'tests/updater/progresstest.cpp',
    'startupcheck': 'tests/updater/startupchecktest.cpp',
}


def run(command, log, timeout):
    with log.open('w', encoding='utf-8') as output:
        result = subprocess.run(command, cwd=ROOT, stdout=output,
                                stderr=subprocess.STDOUT, timeout=timeout)
    if result.returncode:
        print(log.read_text(encoding='utf-8', errors='replace'))
        raise subprocess.CalledProcessError(result.returncode, command)
    print(f'PASS: {log.name}', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=ROOT / 'out/native-updater')
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Run in a Windows x64 MSVC developer shell')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    includes = [f'/I{ROOT / path}' for path in
                ['src/updater', 'src/update/include', 'src/update/src', 'tests/updater']]
    sources = COMMON + list(TARGETS.values())
    run(['cl', '/nologo', '/std:c++17', '/EHsc', '/MT', '/utf-8', '/MP', '/c',
         '/DUNICODE', '/D_UNICODE', '/D_WIN32_WINNT=0x0A00', *includes,
         f'/Fo{output}{os.sep}', *[str(ROOT / path) for path in sources]],
        output / 'compile.log', 300)
    objects = [str(output / (Path(path).stem + '.obj')) for path in COMMON]
    executables = {name: str(output / (name + '.exe')) for name in TARGETS}
    for name, source in TARGETS.items():
        run(['link', '/nologo', '/SUBSYSTEM:CONSOLE', '/OPT:REF',
             f'/OUT:{executables[name]}', *objects,
             str(output / (Path(source).stem + '.obj')),
             'bcrypt.lib', 'advapi32.lib', 'user32.lib', 'gdi32.lib',
             'shell32.lib', 'rstrtmgr.lib'], output / f'link-{name}.log', 60)
    fixture = executables['zzlogg_updater_handofffixture_test']
    cases = [
        ('startupcheck', [executables['startupcheck']], 40),
        ('progress', [executables['progress']], 40),
        ('coordinator', [executables['coordinator'], fixture, executables['ZzLoggUpdate']], 180),
        ('relay-production', [executables['relay'], executables['ZzLoggUpdate'], fixture], 120),
        ('relay-fixture', [executables['relay'], executables['zzlogg_updater_relayfixture'], fixture], 120),
        ('txengine', [executables['txengine'], fixture, executables['ZzLoggUpdateTx']], 300),
    ]
    for name, command, timeout in cases:
        run(command, output / f'test-{name}.log', timeout)
    print('All native updater checks passed; full application/upgrade acceptance is separate.')


if __name__ == '__main__':
    main()
