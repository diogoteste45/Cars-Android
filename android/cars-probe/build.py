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
    p.add_argument('--jobs', type=int, default=2)
    a = p.parse_args()
    root = Path(__file__).resolve().parents[2]
    out = a.out.resolve()
    if out == root or root in out.parents:
        p.error('--out deve ficar fora do repositório para proteger os fontes do jogo')
    if a.jobs < 1:
        p.error('--jobs deve ser positivo')
    exe = a.exe.resolve()
    if exe.stat().st_size != 17893376:
        p.error('Tamanho diferente da versão do Cars usada nesta sonda')
    out.mkdir(parents=True, exist_ok=True)
    gen = out / 'gen'
    run(a.recompiler.resolve(), '--emit', exe, root / 'configs/cars-bringup.toml', out / 'report.json', gen)
    ndk = a.ndk.resolve()
    run('cmake', '-S', root / 'android/cars-probe', '-B', out / 'native',
        '-DCMAKE_TOOLCHAIN_FILE=' + str(ndk / 'build/cmake/android.toolchain.cmake'),
        '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-30', '-DANDROID_STL=c++_static',
        '-DCARS_GENERATED_DIR=' + str(gen), '-DCMAKE_BUILD_TYPE=Release')
    run('cmake', '--build', out / 'native', '--parallel', a.jobs)
    classes, payload = out / 'classes', out / 'payload'
    if classes.exists():
        shutil.rmtree(classes)
    classes.mkdir()
    payload.mkdir(exist_ok=True)
    digest = hashlib.sha256(exe.read_bytes()).hexdigest()
    source = out / 'BuildInput.java'
    source.write_text('package org.contatg.carsrecomp.carsprobe; final class BuildInput {'
                      'static final String SHA256="' + digest + '";}', encoding='utf-8')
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
    run(ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip', '--strip-unneeded', lib)
    license_file = out / "native/SoftFloat-LICENSE.txt"
    if license_file.is_file():
        notice = payload / "assets/licenses/SoftFloat-LICENSE.txt"
        notice.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(license_file, notice)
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
    apk = out / 'CarsRecomp-Cars-Diagnostico-ARM64.apk'
    run(bt / 'apksigner', 'sign', '--ks', key, '--ks-pass', 'pass:android',
        '--key-pass', 'pass:android', '--out', apk, aligned)
    run(bt / 'apksigner', 'verify', '--verbose', apk)
    print(apk)


if __name__ == '__main__':
    main()
