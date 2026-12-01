"""Compila uma sonda privada do Cars; mantém PE e C++ gerado fora do Git."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import zipfile


def run(*args):
    subprocess.run([str(x) for x in args], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--exe', type=Path, required=True)
    p.add_argument('--recompiler', type=Path, required=True)
    p.add_argument('--ndk', type=Path, required=True)
    p.add_argument('--build-tools', type=Path, required=True)
    p.add_argument('--android-jar', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--ecj', type=Path, help='Compilador ECJ opcional, usado se javac não estiver instalado')
    p.add_argument('--unicorn-source', type=Path)
    p.add_argument('--aot', action='store_true', help='Compile generated code without Unicorn')
    p.add_argument('--private-game', action='store_true', help='Local AOT only; never upload output')
    p.add_argument('--config', type=Path)
    p.add_argument('--legacy-dxvk', type=Path, help='Optional locally built Android ABI-compatible DXVK 1.9.2b .so')
    p.add_argument('--legacy-license', type=Path, help='License for the optional legacy backend')
    p.add_argument('--dxvk-source', type=Path, required=True)
    p.add_argument('--graphics-payload', type=Path, required=True)
    p.add_argument('--graphics-assets', type=Path, required=True)
    p.add_argument('--jobs', type=int, default=2)
    a = p.parse_args()
    root = Path(__file__).resolve().parents[2]
    out = a.out.resolve()
    if out == root or root in out.parents:
        p.error('--out deve ficar fora do repositório para proteger os fontes do jogo')
    if a.jobs < 1:
        p.error('--jobs deve ser positivo')
    exe = a.exe.resolve()
    if a.private_game:
        if not a.aot or not a.config:
            p.error('Private game requires --aot --config')
        if exe == root or root in exe.parents:
            p.error('Original executable must be outside repository')
        if __import__('os').environ.get('GITHUB_ACTIONS') == 'true':
            p.error('Proprietary game builds are local only, never in hosted CI')
    elif exe.name != 'fixture.exe':
        p.error('CI accepts only the synthetic fixture.exe')
    if not a.aot and not a.unicorn_source:
        p.error('Diagnostic build requires --unicorn-source')
    if bool(a.legacy_dxvk) != bool(a.legacy_license):
        p.error('Supply both --legacy-dxvk and --legacy-license')
    out.mkdir(parents=True, exist_ok=True)
    gen = out / 'gen'
    config = a.config.resolve() if a.config else root / 'configs/example.toml'
    if gen.exists():
        shutil.rmtree(gen)
    run(a.recompiler.resolve(), '--emit', exe, config, out / 'report.json', gen)
    ndk = a.ndk.resolve()
    run('cmake', '-S', root / 'android/cars-probe', '-B', out / 'native',
        '-DCMAKE_TOOLCHAIN_FILE=' + str(ndk / 'build/cmake/android.toolchain.cmake'),
        '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-30', '-DANDROID_STL=c++_static',
        '-DCARS_GENERATED_DIR=' + str(gen), '-DCMAKE_BUILD_TYPE=Release',
        '-DCARS_DXVK_SOURCE=' + str(a.dxvk_source.resolve()),
        '-DCARS_AOT_ONLY=' + ('ON' if a.aot else 'OFF'),
        '-DCARS_UNICORN_SOURCE=' + (str(a.unicorn_source.resolve()) if a.unicorn_source else ''))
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
    if a.legacy_dxvk:
        # Fail closed: old SDL2-only DXVK is not ABI compatible with this launcher.
        nm = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm'
        symbols = subprocess.check_output([str(nm), '-D', '--defined-only', str(a.legacy_dxvk.resolve())], text=True)
        required = {'Direct3DCreate9', 'dxvk_android_set_window', 'cars_dxvk_set_vulkan_proc', 'cars_dxvk_present_count'}
        exported = {line.split()[-1] for line in symbols.splitlines() if line.split()}
        if not required <= exported:
            p.error('Legacy backend lacks Android WSI ABI: ' + ', '.join(sorted(required-exported)))
        shutil.copyfile(a.legacy_dxvk, lib.parent / 'libdxvk_d3d9_legacy.so')
        shutil.copyfile(a.legacy_license, payload / 'assets/LICENSE-DXVK-LEGACY.txt')
    if a.aot:
        nm = ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm'
        symbols = subprocess.check_output([str(nm), str(lib)], text=True)
        if '__imp__sub_' not in symbols or ' uc_emu_start' in symbols:
            p.error('AOT audit failed: missing generated symbols or Unicorn linked')
    run(ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip', '--strip-unneeded', lib)
    license_file = out / "native/SoftFloat-LICENSE.txt"
    if license_file.is_file():
        notice = payload / "assets/licenses/SoftFloat-LICENSE.txt"
        notice.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(license_file, notice)
    notices = payload / "assets/licenses"
    notices.mkdir(parents=True, exist_ok=True)
    if not a.aot:
        for f in a.unicorn_source.glob("COPYING*"):
            if f.is_file(): shutil.copyfile(f, notices / ("Unicorn-" + f.name))
        (notices / "Unicorn-SOURCE.txt").write_text("Unicorn 2.1.4 (GPL-2.0) source: https://github.com/unicorn-engine/unicorn/tree/8028ec436f2d9376525352dd38ed9ed6b9f6be10\nIntegration source in this repository.\n", encoding="utf-8")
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
    apk = out / ('CarsRecomp-AOT-ARM64.apk' if a.aot else 'CarsRecomp-Cars-Diagnostico-ARM64.apk')
    run(bt / 'apksigner', 'sign', '--ks', key, '--ks-pass', 'pass:android',
        '--key-pass', 'pass:android', '--out', apk, aligned)
    run(bt / 'apksigner', 'verify', '--verbose', apk)
    print(apk)


if __name__ == '__main__':
    main()
