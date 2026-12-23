"""Build both x86 Perl runtimes and one shared perl.exe/wperl.exe.

Requires a prepared compatibility SDK (see README.nt3), 32-bit MinGW GCC,
Python 3.8+, and the external MSVCRT/Unicows runtime files. All generated
files stay in a separate build directory. The source checkout is read only.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess


SDK_FILES = ('dllcrt2.o', 'libmingw32.a', 'libpthread.a', 'libwinpthread.a',
             'libstdc++.a', 'libunicows.a', 'libwspiapi.a')
ARCH_BASE = 'MSWin32-x86-multi-thread-64int'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def copy_changed(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or digest(source) != digest(destination):
        shutil.copyfile(source, destination)


def write_changed(path, text):
    if not path.exists() or path.read_text(encoding='utf-8') != text:
        path.write_text(text, encoding='utf-8')


def run(command, **kwargs):
    return subprocess.check_output(list(map(str, command)), **kwargs)


def snapshot(source, build, resume):
    names = run(['git', '-C', source, 'ls-files', '--cached', '--others',
                 '--exclude-standard', '-z']).split(b'\0')
    files = [Path(os.fsdecode(name)) for name in names if name]
    inputs = {p.as_posix(): digest(source / p) for p in files if (source / p).is_file()}
    record = build / 'source-inputs.json'
    if resume:
        previous = json.loads(record.read_text(encoding='utf-8'))
        if previous['files'] != inputs:
            raise RuntimeError('Source changed; use a fresh build directory')
    else:
        record.write_text(json.dumps({
            'head': run(['git', '-C', source, 'rev-parse', 'HEAD'], text=True).strip(),
            'files': inputs,
        }, indent=2) + '\n', encoding='utf-8')
    for flavor in ('msvcrt', 'crtdll'):
        target = build / flavor / 'src'
        for name in inputs:
            copy_changed(source / name, target / name)


def prepare(build, flavor, compiler, sdk):
    work = build / flavor
    source = work / 'src'
    libs = work / 'lib'
    libs.mkdir(parents=True, exist_ok=True)
    tools = compiler / 'bin'
    gcc = tools / 'gcc.exe'
    ar = tools / 'ar.exe'
    flags = ['-c', '-Os', '-march=pentium', '-mno-sse', '-mno-sse2',
             '-D__MSVCRT_VERSION__=0x600']
    defines = ['-DPERL_WINDOWS_NT3']
    if flavor == 'crtdll':
        defines.append('-DPERL_WINDOWS_NT31')
    for name in SDK_FILES:
        copy_changed(sdk / name, libs / name)
    # Keep native TLS support optional. Ordinary Perl modules must not gain
    # a TLS directory, which Windows 95 cannot load from a DLL.
    run([gcc, *flags, source / 'win32/legacy-tls-data.c', '-o', libs / 'legacy-tls-data.o'])
    run([ar, 'rcs', libs / 'libmingw32.a', libs / 'legacy-tls-data.o'])
    legacy_objects = []
    for name in ('legacy-api.c', 'nt3-utf8.c'):
        obj = libs / (Path(name).stem + '.o')
        run([gcc, *flags, *defines, source / 'win32' / name, '-o', obj])
        legacy_objects.append(obj)
    run([ar, 'rcs', libs / 'libperl-legacy.a', *legacy_objects])
    if flavor == 'crtdll':
        copy_changed(compiler / 'i686-w64-mingw32/lib/libcrtdll.a', libs / 'libmsvcrt.a')
        objects = []
        for name in ('nt31-kernel.c', 'nt31-crt.c',
                     'nt31-runtime/misc/_beginthreadex.c',
                     'nt31-runtime/misc/_endthreadex.c', 'nt31-runtime/misc/setjmp.S'):
            obj = libs / (Path(name).stem + '.o')
            run([gcc, *flags, source / 'win32' / name, '-o', obj])
            objects.append(obj)
        run([ar, 'rcs', libs / 'libperl-nt31.a', *objects])

    # Route only the selected socket imports through PLWS32. Retain every
    # other MinGW import/helper for modern extensions.
    socket = libs / 'nt3-winsock.o'
    run([gcc, *flags, *defines, source / 'win32/nt3-winsock.c', '-o', socket])
    symbols = run([tools / 'nm.exe', socket], text=True)
    exports = [(name, full[1:]) for full, name in
               re.findall(r'\bT (_PerlNT3_([A-Za-z0-9_]+)@\d+)', symbols)]
    exports.append(('PerlNT3IsSocket', 'PerlNT3IsSocket@4'))
    if flavor == 'crtdll':
        exports.append(('PerlNT31RetainSocket', 'PerlNT31RetainSocket@4'))
    definition = work / 'socket.def'
    definition.write_text('LIBRARY PLWS32.dll\nEXPORTS\n' +
                          '\n'.join(a + '=' + b for a, b in exports) + '\n')
    bridge = work / 'PLWS32.dll'
    run([gcc, '-shared', '-nostdlib', '-s',
         '-Wl,--entry,_DllMain@12,--major-os-version,3,--minor-os-version,10,'
         '--major-subsystem-version,3,--minor-subsystem-version,10',
         socket, definition, '-lkernel32', '-o', bridge])
    decorated = [name + '@' + full.rsplit('@', 1)[1] for name, full in exports]
    imports = work / 'socket-import.def'
    imports.write_text('LIBRARY PLWS32.dll\nEXPORTS\n' + '\n'.join(decorated) + '\n')
    library = libs / 'libws2_32.a'
    if library.exists():
        library.unlink()  # Owned generated archive, rebuilt from pinned inputs.
    run([tools / 'dlltool.exe', '-k', '-d', imports, '-D', 'PLWS32.dll', '-l', library])
    original = compiler / 'i686-w64-mingw32/lib/libws2_32.a'
    members = work / 'socket-members'
    members.mkdir(exist_ok=True)
    run([ar, 'x', original], cwd=members)
    replacements = {'__imp__' + name for name in decorated}
    excluded = set()
    for line in run([tools / 'nm.exe', '-g', '--defined-only', '-A', original], text=True).splitlines():
        fields = line.rsplit(':', 2)
        if len(fields) == 3 and fields[2].split() and fields[2].split()[-1] in replacements:
            excluded.add(fields[1])
    objects = sorted(p for p in members.glob('*.o') if p.name not in excluded)
    for start in range(0, len(objects), 32):
        run([ar, 'rcs', library, *objects[start:start + 32]])
    for directory in (source, source / 't'):
        copy_changed(bridge, directory / bridge.name)
    arch = ARCH_BASE + '-' + flavor
    for directory in (source / 'lib/CORE', work / 'runtime/lib' / arch / 'CORE'):
        for path in libs.iterdir():
            if path.is_file():
                copy_changed(path, directory / path.name)
    return work, arch


def build_one(options, flavor):
    work, arch = prepare(options.build, flavor, options.compiler, options.sdk)
    core = work / 'runtime/lib' / arch / 'CORE'
    deps = work / 'legacy-deps.mk'
    extra_flags = ''
    extra_libs = ''
    if flavor == 'crtdll':
        extra_flags = (' -mcrtdll=crtdll -Wl,-u,__imp___beginthreadex,'
                       '-u,__imp___endthreadex,-u,__lock,-u,__unlock,-u,_PerlNT31Version@4')
        extra_libs = '-lperl-nt31 '
    write_changed(deps, '\n'.join([
        '# Generated compatibility dependencies. Keep flags out of LIBFILES.',
        'LINK_FLAGS += -B"$(INST_COREDIR)/" -static -static-libgcc -static-libstdc++'
        ' -Wl,--major-os-version,3,--minor-os-version,10,'
        '--major-subsystem-version,3,--minor-subsystem-version,10' + extra_flags,
        'LIBFILES := ' + extra_libs + '-lperl-legacy -lunicows -lwspiapi $(LIBFILES)',
        'EXTRALIBDIRS := $(INST_COREDIR)',
        '$(WIN32_OBJ) perllib$(o): legacy-api.h',
        '..\\config.sh: ' + deps.as_posix(),
        '',
    ]))
    env = dict(os.environ, LC_ALL='C', LANG='C')
    env['PATH'] = os.pathsep.join([str(options.build / 'tools'),
                                 str(options.compiler / 'bin'),
                                 str(Path(os.environ['SystemRoot']) / 'System32'),
                                 os.environ['SystemRoot']])
    make = options.compiler / 'bin/mingw32-make.exe'
    command = [make, '-f', 'GNUmakefile', '-f', deps, '-f', 'legacy-launcher.mk',
               '-j' + str(options.jobs), 'CCTYPE=GCC', 'WIN64=undef',
               'CCHOME=' + str(options.compiler), 'PLMAKE=mingw32-make',
               'INST_TOP=' + str(work / 'runtime'), 'USE_64_BIT_INT=define',
               'ARCHNAME=' + arch, 'INST_ARCH=\\' + arch,
               'BUILDOPTEXTRA=-DPERL_LEGACY_WINDOWS -DPERL_WINDOWS_NT3' +
               (' -DPERL_WINDOWS_NT31' if flavor == 'crtdll' else ''),
               'OPTIMIZE=-Os -march=pentium -mtune=generic -mno-sse -mno-sse2']
    targets = ['all', 'legacy-entry', 'legacy-launchers', 'installbare']
    if options.startup_checks:
        targets.append('legacy-startup-check')
    for target in targets:
        log = work / ('build-' + target + '.log')
        with log.open('wb') as output:
            result = subprocess.run(list(map(str, command)) + [target],
                                    cwd=work / 'src/win32', env=env,
                                    stdout=output, stderr=subprocess.STDOUT)
        if result.returncode:
            print('\n'.join(log.read_text(errors='replace').splitlines()[-25:]), flush=True)
            raise RuntimeError(flavor + ' ' + target + ' failed: ' + str(log))
        print(flavor + ': ' + target + ' passed', flush=True)
    native = work / 'runtime/bin' / arch
    copy_changed(work / 'src/perlexe-start.dll', native / 'perlexe-start.dll')
    copy_changed(work / 'src/perlglob-start.dll', native / 'perlglob-start.dll')
    copy_changed(work / 'PLWS32.dll', native / 'PLWS32.dll')
    return work


def package(options):
    package = options.build / 'package'
    package.mkdir()
    aliases = re.compile(r'\A(?:perl(?:[0-9.]+)?|wperl)\.exe\Z', re.I)
    for flavor in ('msvcrt', 'crtdll'):
        runtime = options.build / flavor / 'runtime'
        for source in runtime.rglob('*'):
            if not source.is_file():
                continue
            relative = source.relative_to(runtime)
            if relative == Path('bin/PLWS32.dll'):
                continue
            if relative.parts[:2] == ('lib', 'CORE'):
                continue  # Native SDKs are installed under each architecture.
            if relative.parts[0] == 'bin' and len(relative.parts) > 2 and aliases.match(source.name):
                continue
            destination = package / relative
            if destination.exists() and digest(source) != digest(destination):
                raise RuntimeError('Different shared file: ' + str(relative))
            copy_changed(source, destination)
    # Identical pure Perl wrappers can be shared. Config and native code stay
    # separate; no modules from the other CRT are added to @INC.
    first = package / 'lib' / (ARCH_BASE + '-crtdll')
    second = package / 'lib' / (ARCH_BASE + '-msvcrt')
    for source in sorted(first.rglob('*')):
        if not source.is_file() or 'CORE' in source.parts or source.suffix not in ('.pm', '.pl', '.al', '.pod'):
            continue
        relative = source.relative_to(first)
        other = second / relative
        if not other.is_file() or digest(source) != digest(other):
            continue
        destination = package / 'lib' / relative
        if destination.exists() and digest(source) != digest(destination):
            raise RuntimeError('Different shared wrapper: ' + str(relative))
        copy_changed(source, destination)
        source.unlink()
        other.unlink()
    native = package / 'bin' / (ARCH_BASE + '-msvcrt')
    copy_changed(options.msvcrt, native / 'msvcrt.dll')
    copy_changed(options.unicows, native / 'unicows.dll')
    for name, output in (('perl-launcher.exe', 'perl.exe'), ('wperl-launcher.exe', 'wperl.exe'),
                         ('perlglob-launcher.exe', 'perlglob.exe')):
        copy_changed(options.build / 'msvcrt/src' / name, package / 'bin' / output)
    for source in (options.build / 'msvcrt/runtime/bin' / (ARCH_BASE + '-msvcrt')).glob('perl[0-9]*.exe'):
        copy_changed(package / 'bin/perl.exe', package / 'bin' / source.name)
    for flavor in ('msvcrt', 'crtdll'):
        core = package / 'lib' / (ARCH_BASE + '-' + flavor) / 'CORE'
        (core / 'legacy-prefix.txt').write_text(str(options.build / flavor / 'runtime') + '\n')
    copy_changed(options.build / 'msvcrt/src/win32/relocate-legacy.pl', package / 'bin/relocate-perl-sdk.pl')
    run([package / 'bin/perl.exe', package / 'bin/relocate-perl-sdk.pl'],
        env=dict(os.environ, LC_ALL='C', LANG='C'))
    manifest = {p.relative_to(package).as_posix(): {'bytes': p.stat().st_size, 'sha256': digest(p)}
                for p in sorted(package.rglob('*')) if p.is_file()}
    (options.build / 'package.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print('Package: ' + str(package), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', required=True, type=Path, help='32-bit MinGW installation root')
    parser.add_argument('--sdk', required=True, type=Path, help='prepared compatibility library directory')
    parser.add_argument('--msvcrt', required=True, type=Path, help='compatible private redistributable DLL')
    parser.add_argument('--unicows', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path, help='new build directory outside this checkout')
    parser.add_argument('--jobs', type=int, default=8, help='parallel make jobs per CRT')
    parser.add_argument('--resume', action='store_true', help='resume only with identical source and SDK inputs')
    parser.add_argument('--startup-checks', action='store_true', help='also build differential CRT startup probes')
    options = parser.parse_args()
    for name in ('compiler', 'sdk', 'msvcrt', 'unicows', 'build'):
        setattr(options, name, getattr(options, name).resolve())
    source = Path(__file__).resolve().parent.parent
    if source == options.build or source in options.build.parents:
        parser.error('--build must be outside the source checkout')
    if options.build == options.sdk or options.sdk in options.build.parents:
        parser.error('--build must be outside the input SDK')
    target = run([options.compiler / 'bin/gcc.exe', '-dumpmachine'], text=True).strip()
    if target != 'i686-w64-mingw32':
        parser.error('expected i686-w64-mingw32 compiler, got ' + target)
    inputs = {name: digest(options.sdk / name) for name in SDK_FILES}
    inputs.update(msvcrt=digest(options.msvcrt), unicows=digest(options.unicows), compiler=str(options.compiler))
    inputs['tools'] = {name: digest(options.compiler / 'bin' / name)
                      for name in ('gcc.exe', 'g++.exe', 'ar.exe', 'dlltool.exe', 'mingw32-make.exe')}
    if options.resume:
        if json.loads((options.build / 'sdk-inputs.json').read_text()) != inputs:
            parser.error('SDK inputs changed; use a fresh build directory')
    else:
        options.build.mkdir(parents=True)
        (options.build / 'sdk-inputs.json').write_text(json.dumps(inputs, indent=2) + '\n')
    snapshot(source, options.build, options.resume)
    tools = options.build / 'tools'
    tools.mkdir(exist_ok=True)
    copy_changed(options.compiler / 'bin/mingw32-make.exe', tools / 'gmake.exe')
    with ThreadPoolExecutor(max_workers=2) as pool:
        futures = [pool.submit(build_one, options, flavor) for flavor in ('msvcrt', 'crtdll')]
        errors = []
        for future in futures:
            try:
                future.result()
            except Exception as error:
                errors.append(error)
        if errors:
            raise RuntimeError('; '.join(map(str, errors)))
    package(options)


if __name__ == '__main__':
    main()
