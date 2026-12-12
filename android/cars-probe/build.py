"""Compila uma sonda privada do Cars; mantém PE e C++ gerado fora do Git."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import zipfile


def warm_index(paths, gen):
    # Address hints never extend AOT coverage. Guest bytes are checked at runtime.
    seen = set()
    for path in paths:
        with path.open(encoding="utf-8") as stream:
            if stream.readline().split() != ["eip_before_step", "target", "section"]:
                raise ValueError("Expected missing-blocks TSV")
            for line in stream:
                fields = line.rstrip().split("\t")
                if len(fields) != 3 or not fields[1].isascii() or not fields[1].isdigit():
                    raise ValueError("Invalid startup trace")
                ip = int(fields[1])
                if not 0 < ip <= 0xffffffff:
                    raise ValueError("Invalid guest address")
                seen.add(ip)
                if len(seen) >= 32768:
                    break
        if len(seen) >= 32768:
            break
    if seen:
        (gen / "cars_startup_index.inc").write_text(
            "".join(f"{ip}u,\n" for ip in sorted(seen)), encoding="ascii")
    return len(seen)


def run(*args):
    subprocess.run([str(x) for x in args], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--exe', type=Path, required=True)
    p.add_argument('--startup-trace', type=Path, action='append', default=[],
                   help='Private interpreter address hints, outside the checkout')
    p.add_argument('--recompiler', type=Path, required=True)
    p.add_argument('--ndk', type=Path, required=True)
    p.add_argument('--build-tools', type=Path, required=True)
    p.add_argument('--android-jar', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--ecj', type=Path, help='Compilador ECJ opcional, usado se javac não estiver instalado')
    p.add_argument('--aot', action='store_true', default=True, help='Compatibility flag; AOT is always enabled')
    p.add_argument('--private-game', action='store_true', help='Local AOT only; never upload output')
    p.add_argument('--config', type=Path)
    p.add_argument('--coverage', type=Path, help='Verified static block TSV; required for a private game AOT build')
    p.add_argument('--writes-audit', type=Path, help='Executable writes from the same verified checkpoint')
    p.add_argument('--dynamic-generations', type=Path, help='Hash-only dynamic ranges from the same checkpoint')
    p.add_argument('--legacy-dxvk', type=Path, help='Optional locally built Android ABI-compatible DXVK 1.9.2b .so')
    p.add_argument('--legacy-license', type=Path, help='License for the optional legacy backend')
    p.add_argument('--dxvk-source', type=Path, required=True)
    p.add_argument('--graphics-payload', type=Path, required=True)
    p.add_argument('--graphics-assets', type=Path, required=True)
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('--low-memory', action='store_true')
    p.add_argument('--ccache', type=Path, help='Native compiler launcher')
    p.add_argument('--ffmpeg-dir', type=Path, help='Native Android ARM64 FFmpeg prefix (LGPL)')
    p.add_argument('--native-toolchain', type=Path, help='Optional compatible ARM64-host Android CMake toolchain')
    a = p.parse_args()
    root = Path(__file__).resolve().parents[2]
    out = a.out.resolve()
    if out == root or root in out.parents:
        p.error('--out deve ficar fora do repositório para proteger os fontes do jogo')
    if a.jobs < 1:
        p.error('--jobs deve ser positivo')
    exe = a.exe.resolve()
    if a.private_game:
        if not a.aot or not a.config or not a.coverage:
            p.error('Private game requires --aot --config --coverage (verified static blocks)')
        if hashlib.sha256(exe.read_bytes()).hexdigest() != '346830f5a837ba8e46657f5dc3625ed1555c8656f7ea3020123923c720f114e2':
            p.error('Cars.exe SHA256 does not match the verified coverage input')
        if not a.coverage.is_file():
            p.error('Verified coverage TSV missing')
        if exe == root or root in exe.parents:
            p.error('Original executable must be outside repository')
        if __import__('os').environ.get('GITHUB_ACTIONS') == 'true':
            p.error('Proprietary game builds are local only, never in hosted CI')
    elif exe.name != 'fixture.exe':
        p.error('CI accepts only the synthetic fixture.exe')
    if a.dynamic_generations and not a.writes_audit:
        p.error('--dynamic-generations requires --writes-audit')
    for checkpoint in (a.writes_audit, a.dynamic_generations, *a.startup_trace):
        if checkpoint and (not a.private_game or not checkpoint.is_file() or root in checkpoint.resolve().parents):
            p.error('Audit inputs require a local game build and must be files outside the checkout')
    if bool(a.legacy_dxvk) != bool(a.legacy_license):
        p.error('Supply both --legacy-dxvk and --legacy-license')
    out.mkdir(parents=True, exist_ok=True)
    gen = out / 'gen'
    config = a.config.resolve() if a.config else root / 'configs/example.toml'
    if gen.exists():
        shutil.rmtree(gen)
    extra = ['--seeds-coverage', a.coverage.resolve(), '--verified-only'] if a.coverage else []
    if a.writes_audit:
        extra.extend(('--writes-audit', a.writes_audit.resolve()))
    if a.dynamic_generations:
        extra.extend(('--dynamic-generations', a.dynamic_generations.resolve()))
    run(a.recompiler.resolve(), '--emit', exe, config, out / 'report.json', gen, *extra)
    if a.startup_trace:
        print('Private startup hints:', warm_index(a.startup_trace, gen))
    ndk = a.ndk.resolve()
    # Discover the actual host tools, including community ARM64-host NDKs.
    # The selected compiler must execute on this host; do not silently use
    # an x86_64 toolchain under CPU emulation.
    prebuilt = ndk / 'toolchains/llvm/prebuilt'
    import platform
    machine = platform.machine().lower()
    tags = {'aarch64': ('linux-aarch64', 'linux-arm64', 'android-aarch64'),
            'arm64': ('linux-arm64', 'linux-aarch64', 'darwin-arm64', 'android-aarch64'),
            'x86_64': ('linux-x86_64', 'darwin-x86_64'),
            'amd64': ('windows-x86_64', 'linux-x86_64')}.get(machine, ())
    candidates = [prebuilt / tag / 'bin' for tag in tags]
    bin_dir = next((d for d in candidates if (d / 'llvm-nm').is_file()), None)
    if bin_dir is None:
        p.error('No LLVM host tools for ' + machine + ' in ' + str(prebuilt))
    try:
        subprocess.run([str(bin_dir / 'clang'), '--version'], check=True, stdout=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError) as exc:
        p.error('The selected NDK compiler cannot run on this host: ' + str(exc))
    ffmpeg = a.ffmpeg_dir or (a.graphics_payload.resolve().parent / 'ffmpeg')
    if not (ffmpeg / 'include/libavformat/avformat.h').is_file():
        p.error('Native Bink backend required: provide --ffmpeg-dir or the new graphics SDK')
    launch = ['-DCMAKE_C_COMPILER_LAUNCHER='+str(a.ccache.resolve()),
              '-DCMAKE_CXX_COMPILER_LAUNCHER='+str(a.ccache.resolve())] if a.ccache else []
    run('cmake', '-S', root / 'android/cars-probe', '-B', out / 'native',
        '-DCMAKE_TOOLCHAIN_FILE=' + str(a.native_toolchain.resolve() if a.native_toolchain else ndk / 'build/cmake/android.toolchain.cmake'),
        '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-30', '-DANDROID_STL=c++_static',
        '-DCARS_GENERATED_DIR=' + str(gen), '-DCMAKE_BUILD_TYPE=Release',
        '-DCARS_DXVK_SOURCE=' + str(a.dxvk_source.resolve()),
        '-DCARS_FFMPEG_DIR=' + str(ffmpeg.resolve()),
        '-DCARS_AOT_ONLY=ON', '-DCARS_ENABLE_UNICORN=OFF', '-DCARS_UNICORN_ONLY=OFF', '-DCARS_UNICORN_SOURCE=',
        '-DCARS_LOW_MEMORY='+('ON' if a.low_memory else 'OFF'), *launch)
    run('cmake', '--build', out / 'native', '--parallel', a.jobs)
    classes, payload = out / 'classes', out / 'payload'
    if classes.exists():
        shutil.rmtree(classes)
    classes.mkdir()
    if payload.exists():
        shutil.rmtree(payload)
    payload.mkdir()
    digest = hashlib.sha256(exe.read_bytes()).hexdigest()
    source = out / 'BuildInput.java'
    source.write_text('package org.contatg.carsrecomp.carsprobe; final class BuildInput {'
                      'static final String SHA256="' + digest + '";'
                      'static final boolean AOT=' + str(a.aot).lower() + ';}', encoding='utf-8')
    java_sources = [*sorted((root / 'android/cars-probe').glob('*.java')), source]
    jar = a.android_jar.resolve()
    if a.ecj:
        run('java', '-jar', a.ecj.resolve(), '-8', '-warn:none', '-classpath', jar,
            '-d', classes, *java_sources)
    else:
        run('javac', '--release', '8', '-classpath', jar, '-d', classes, *java_sources)
    with zipfile.ZipFile(out / 'classes.jar', 'w') as archive:
        for f in classes.rglob('*.class'):
            archive.write(f, f.relative_to(classes))
    bt = a.build_tools.resolve()
    run(bt / 'd8', '--min-api', '30', '--lib', jar, '--output', payload, out / 'classes.jar')
    unsigned, aligned = out / 'unsigned.apk', out / 'aligned.apk'
    run(bt / 'aapt2', 'link', '-I', jar, '--manifest', root / 'android/cars-probe/AndroidManifest.xml', '-o', unsigned)
    lib = payload / 'lib/arm64-v8a/libcars_cars_probe.so'
    lib.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(out / 'native/libcars_cars_probe.so', lib)
    for name in ('dxvk_d3d9', 'adrenotools', 'hook_impl', 'main_hook', 'file_redirect_hook', 'gsl_alloc_hook'):
        source = a.graphics_payload / 'lib/arm64-v8a' / ('lib' + name + '.so')
        if not source.is_file():
            p.error('Biblioteca gráfica ausente: ' + str(source))
        shutil.copyfile(source, lib.parent / source.name)
    shutil.copytree(a.graphics_assets, payload / 'assets', dirs_exist_ok=True)
    for name in ('avformat', 'avcodec', 'swscale', 'swresample', 'avutil'):
        source = ffmpeg / 'lib' / ('lib' + name + '.so')
        shutil.copyfile(source, lib.parent / source.name)
    for name in ('COPYING.LGPLv2.1', 'FFMPEG-SOURCE.txt'):
        shutil.copyfile(ffmpeg / name, payload / 'assets' / name)
    if a.legacy_dxvk:
        # Fail closed: old SDL2-only DXVK is not ABI compatible with this launcher.
        nm = bin_dir / 'llvm-nm'
        symbols = subprocess.check_output([str(nm), '-D', '--defined-only', str(a.legacy_dxvk.resolve())], text=True)
        required = {'Direct3DCreate9', 'dxvk_android_set_window', 'cars_dxvk_set_vulkan_proc', 'cars_dxvk_present_count'}
        exported = {line.split()[-1] for line in symbols.splitlines() if line.split()}
        if not required <= exported:
            p.error('Legacy backend lacks Android WSI ABI: ' + ', '.join(sorted(required-exported)))
        shutil.copyfile(a.legacy_dxvk, lib.parent / 'libdxvk_d3d9_legacy.so')
        shutil.copyfile(a.legacy_license, payload / 'assets/LICENSE-DXVK-LEGACY.txt')
    nm = bin_dir / 'llvm-nm'
    readelf = nm.with_name('llvm-readelf')
    symbols = subprocess.check_output([str(nm), str(lib)], text=True)
    if '__imp__sub_' not in symbols:
        p.error('AOT audit failed: missing generated symbols')
    for so in lib.parent.glob('*.so'):
        deps = subprocess.check_output([str(readelf), '-d', str(so)], text=True)
        syms = subprocess.check_output([str(nm), str(so)], text=True, stderr=subprocess.DEVNULL)
        if 'unicorn' in so.name.lower() or 'unicorn' in deps.lower() or any(line.split() and line.split()[-1].split('@')[0] in {'uc_emu_start', 'uc_open', 'uc_mem_map', 'uc_hook_add'} for line in syms.splitlines()):
            p.error('AOT audit failed: CPU emulator detected in ' + so.name)
    run(bin_dir / 'llvm-strip', '--strip-unneeded', lib)
    license_file = out / "native/SoftFloat-LICENSE.txt"
    if license_file.is_file():
        notice = payload / "assets/licenses/SoftFloat-LICENSE.txt"
        notice.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(license_file, notice)
    notices = payload / "assets/licenses"
    notices.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(unsigned, 'a', compression=zipfile.ZIP_DEFLATED) as archive:
        for f in payload.rglob('*'):
            if f.is_file():
                archive.write(f, f.relative_to(payload))
    run(bt / 'zipalign', '-P', '16', '-f', '4', unsigned, aligned)
    key = out / 'debug.jks'
    if not key.exists():
        run('keytool', '-genkeypair', '-keystore', key, '-storepass', 'android', '-keypass', 'android',
            '-alias', 'androiddebugkey', '-dname', 'CN=CarsRecomp Development',
            '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000')
    apk = out / 'CarsRecomp-AOT-ARM64.apk'
    run(bt / 'apksigner', 'sign', '--ks', key, '--ks-pass', 'pass:android',
        '--key-pass', 'pass:android', '--out', apk, aligned)
    run(bt / 'apksigner', 'verify', '--verbose', apk)
    print(apk)


if __name__ == '__main__':
    main()
