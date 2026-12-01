"""Medições locais do Marco 0, sem incluir o PE ou os fontes gerados no ZIP."""

import argparse
from collections import deque, Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile
import time
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--config", type=Path, default=ROOT / "configs/example.toml")
    parser.add_argument("--carsrecomp", type=Path, default=ROOT / "build/carsrecomp")
    parser.add_argument("--out", type=Path, default=Path("cars-bringup.zip"))
    parser.add_argument("--timeout", type=int, default=300, help="Segundos por comando")
    parser.add_argument("--emit-only", action="store_true", help="Gera e mede o C++ sem compilar")
    parser.add_argument("--jobs", type=int, default=1, help="Unidades compiladas em paralelo")
    parser.add_argument("--compile-budget", type=int, help="Limite total da compilação em segundos")
    parser.add_argument("--run", action="store_true", help="Executa o PE localmente se não houver traps")
    parser.add_argument("--probe-startup", action="store_true",
                        help="Com --run, permite a sondagem mesmo com traps no inventário")
    parser.add_argument("--lenient-imports", action="store_true",
                        help="Sondagem diagnóstica de imports sem HLE, exclusiva do CI")
    parser.add_argument("--dxvk-library", type=Path)
    parser.add_argument("--dxvk-includes", help="Diretórios de headers do DXVK separados por ;")
    args = parser.parse_args()
    if args.lenient_imports and (not args.probe_startup or os.environ.get("GITHUB_ACTIONS") != "true"):
        parser.error("--lenient-imports exige --probe-startup no CI")
    if args.probe_startup and not args.run:
        parser.error('--probe-startup exige --run')
    if args.emit_only and args.run:
        parser.error('--emit-only é incompatível com --run')
    if args.compile_budget is not None and args.compile_budget < 1:
        parser.error('--compile-budget deve ser positivo')
    if args.run and (not args.dxvk_library or not args.dxvk_includes):
        parser.error("--run exige --dxvk-library e --dxvk-includes")
    if args.out.exists() or args.out.is_symlink():
        parser.error("arquivo de saída já existe; escolha outro caminho com --out")
    if args.jobs < 1:
        parser.error("--jobs deve ser positivo")
    if args.timeout < 1:
        parser.error("--timeout deve ser positivo")
    return args


def command(argv, log, timeout, *, cwd=ROOT, env=None, capture_guest=False):
    with log.open("ab") as stream:
        stream.write(("$ " + " ".join(map(str, argv)) + "\n").encode())
        stream.flush()
        try:
            with subprocess.Popen(argv, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                                  stdout=stream, stderr=subprocess.STDOUT,
                                  start_new_session=True) as process:
                try:
                    return process.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    if capture_guest:
                        try:
                            os.kill(process.pid, signal.SIGUSR1)
                            process.wait(timeout=1)
                        except (ProcessLookupError, subprocess.TimeoutExpired):
                            pass
                    try:
                        os.killpg(process.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    process.wait()
                    stream.write(f"Limite de {timeout} s excedido.\n".encode())
                    return 124
        except OSError as error:
            stream.write(f"Falha ao iniciar: {error}\n".encode())
            return 127


def trap_report(source, output, report):
    counts = Counter()
    examples = defaultdict(list)
    per_function = Counter()
    samples = []
    if not source.is_file():
        output.write_text("Lista de traps indisponível.\n", encoding="utf-8")
        return None
    with source.open(encoding="utf-8") as lines:
        next(lines, None)
        for line in lines:
            fields = line.split("|", maxsplit=3)
            if len(fields) < 3:
                continue
            function, address, reason = (field.strip() for field in fields[:3])
            mnemonic = reason.split(" (", 1)[0]
            counts[mnemonic] += 1
            per_function[function] += 1
            if mnemonic != "add" and len(fields) == 4 and len(samples) < 400:
                samples.append(line)
            if len(examples[mnemonic]) < 5:
                examples[mnemonic].append(f"{address} (função {function})")
    with output.open("w", encoding="utf-8") as stream:
        stream.write("Mnemônico\tOcorrências\tExemplos\n")
        for mnemonic, count in sorted(counts.items(), key=lambda item: (-item[1], item[0])):
            stream.write(f"{mnemonic}\t{count}\t{', '.join(examples[mnemonic])}\n")
    (output.parent / "traps-amostras.txt").write_text(
        "Função | Endereço | Motivo | Instrução Intel\n" + "".join(samples), encoding="utf-8")
    rows = ["Função\tSeção\tTraps\tBytes decodificados\t% bytes 0x00"]
    metadata = {fn["va"]: fn for fn in report.get("functions", [])}
    for address, count in per_function.most_common(30):
        fn = metadata.get(address, {})
        rva = int(fn.get("rva", "0"), 0)
        section = next((x["name"] for x in report.get("section_evidence", [])
                        if 0 <= rva - int(x["rva"], 0) < max(x["raw_size"], x["virtual_size"])), "?")
        size = fn.get("decoded_bytes", 0)
        percent = 100 * fn.get("zero_bytes", 0) / size if size else 0
        rows.append(f"{address}\t{section}\t{count}\t{size}\t{percent:.2f}")
    (output.parent / "funcoes-maiores.tsv").write_text("\n".join(rows) + "\n", encoding="utf-8")
    return sum(counts.values())


def describe_sections(report, output):
    sections = report.get("section_evidence", [])
    labels = {section["index"]: section["name"] for section in sections}
    with output.open("w", encoding="utf-8") as stream:
        stream.write("Análise estática de instruções alcançadas pelo descobridor. "
                     "Acessos indiretos, código não descoberto e escrita em execução podem escapar.\n"
                     "Uma escrita absoluta indica código que pode alterar uma seção executável. "
                     "A análise não confirma autodecriptação.\n\n")
        stream.write("Seção\tRVA\tVirtual\tDisco\tZeros no arquivo\tCauda virtual\tPermissões\tEntry\tInstruções\t"
                     "CALLs recebidos (origem: sites)\tEscritas absolutas recebidas\t"
                     "Mesma seção\tSites de escrita dinâmica na origem\tExemplos (instrução: alvo)\tClassificação\n")
        for section in sections:
            flags = section["characteristics"]
            permissions = "".join(letter if flags & bit else "-" for letter, bit in
                                  (("R", 0x40000000), ("W", 0x80000000), ("X", 0x20000000)))
            call_sites = ", ".join(f"{labels[item['section']]}: {item['sites']}" for item in section["callers"])
            examples = ", ".join(f"{item['site']}: {item['target']}" for item in section["write_examples"])
            raw_size = section["raw_size"]
            zeros = section.get("raw_zero_bytes", 0)
            if raw_size and zeros == raw_size:
                classification = "zeros no arquivo"
            elif raw_size and zeros / raw_size >= 0.95:
                classification = "predomínio de zeros no arquivo"
            elif section["absolute_writes_to_executable"]:
                classification = "seção executável com destino de escrita absoluta"
            elif section["decoded_sites"]:
                classification = "código descoberto"
            elif flags & 0x20000000:
                classification = "executável sem código descoberto"
            else:
                classification = "seção sem permissão de execução"
            fields = (section["name"], section["rva"], section["virtual_size"], section["raw_size"], zeros, section.get("virtual_tail_bytes", 0),
                      permissions, "sim" if section["entry"] else "não", section["decoded_sites"],
                      call_sites, section["absolute_writes_to_executable"],
                      section["absolute_writes_from_same_section"], section["dynamic_write_sites"],
                      examples, classification)
            stream.write("\t".join(str(field).replace("\t", "\\t").replace("\n", "\\n") for field in fields) + "\n")


def analyse(args, work, output):
    report_file = output / "relatorio.json"
    generated = work / "gerado"
    compiler_log = output / "compilacao.log"
    execute_log = output / "execucao.log"
    timing = output / "tempo-emit.txt"
    timer = shutil.which("time")
    summary = ["Marco 0 — inventário local PE32", f"Entrada: {args.exe.name}"]
    status = 0
    report = {}
    try:
        if not timer:
            raise OSError("GNU time ausente no PATH. No Termux: pkg install time")
        emit = command([timer, "-f", "tempo_segundos=%e\nrss_maximo_kib=%M",
                        "-o", timing, args.carsrecomp.resolve(), "--emit", args.exe.resolve(),
                        args.config.resolve(), report_file, generated], output / "emit.log", args.timeout)
        summary.append(f"--emit: código {emit}")
        if timing.is_file():
            summary.extend(timing.read_text(encoding="utf-8").splitlines())
        if report_file.is_file():
            report = json.loads(report_file.read_text(encoding="utf-8"))
            summary.append(f"Funções descobertas: {report['summary']['function_candidates']}")
            summary.append(f"Descoberta dentro do orçamento: {report['complete_within_budget']}")
            describe_sections(report, output / "secoes.tsv")
            if not report.get("section_evidence") or not report["complete_within_budget"]:
                status = 1
        else:
            status = 1
        trap_file = generated / "instrucoes_nao_suportadas.txt"
        if trap_file.is_file():
            shutil.copyfile(trap_file, output / trap_file.name)
        jump_file = generated / "saltos_indiretos.tsv"
        if jump_file.is_file():
            shutil.copyfile(jump_file, output / jump_file.name)
        traps = trap_report(trap_file, output / "traps-por-mnemonico.tsv", report)
        summary.append(f"Ocorrências com trap: {traps if traps is not None else 'indisponível'}")

        sources = sorted(generated.glob("funcoes_*.cpp"))
        headers = list(generated.glob("*.hpp"))
        cpp_total = sum(source.stat().st_size for source in sources)
        summary.append(f"C++ gerado: {cpp_total} bytes em {len(sources)} unidade(s)")
        summary.append(f"Headers gerados: {sum(header.stat().st_size for header in headers)} bytes")
        summary.append("Particionamento: " + ("múltiplas unidades" if len(sources) > 1 else
                                              "unidade única observada" if sources else "indisponível"))
        print(f'--emit: código {emit}, {len(sources)} unidade(s), {cpp_total} bytes', flush=True)
        separate_compile = not (args.emit_only or args.probe_startup)
        deadline = time.monotonic() + args.compile_budget if args.compile_budget else None
        def compile_unit(item):
            index, source = item
            unit_log = work / f"compilacao-{index}.log"
            remaining = max(0, int(deadline - time.monotonic())) if deadline is not None else args.timeout
            if separate_compile and emit == 0 and remaining:
                print(f"Compilando {source.name} ({index + 1}/{len(sources)})", flush=True)
            result = command([os.environ.get("CXX", "c++"), "-std=c++20", "-O0", "-c", source,
                              "-o", work / f"unidade-{index}.o"], unit_log, min(remaining, args.timeout)) if emit == 0 and separate_compile and remaining else None
            return source.name, source.stat().st_size, result
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            units = list(pool.map(compile_unit, enumerate(sources)))
        with compiler_log.open("wb") as combined:
            for index in range(len(sources)):
                log = work / f"compilacao-{index}.log"
                if log.is_file():
                    with log.open("rb") as stream:
                        shutil.copyfileobj(stream, combined)
        (output / "unidades.tsv").write_text("Arquivo\tBytes\tCódigo do compilador\n" +
            "".join(f"{name}\t{size}\t{code}\n" for name, size, code in units), encoding="utf-8")
        successful = sum(code == 0 for _, _, code in units)
        summary.append(f"Host da compilação: {os.uname().machine}")
        if args.emit_only:
            summary.append("Compilação C++: fora desta medição (--emit-only)")
        elif args.probe_startup:
            summary.append("Compilação C++: integrada ao build do runner para evitar recompilar as unidades.")
        else:
            summary.append(f"Compilação C++ sem link: {successful}/{len(units)} unidade(s)")
        if emit or traps is None or not units or (separate_compile and successful != len(units)):
            status = 1

        if args.run and status == 0 and (traps == 0 or args.probe_startup):
            build = work / "runtime"
            config = command(["cmake", "-S", ROOT / "runtime", "-B", build,
                              "-DCARS_BUILD_POC_RUN=ON", f"-DCARS_GENERATED_DIR={generated}",
                              f"-DCARS_DXVK_NATIVE_INCLUDE_DIRS={args.dxvk_includes}", "-DCARS_ENABLE_UNICORN="+("ON" if os.environ.get("CARS_CPU_UNICORN") else "OFF"), "-DCARS_UNICORN_ONLY="+("ON" if os.environ.get("CARS_CPU_UNICORN") else "OFF")], execute_log, args.timeout)
            result = config or command(["cmake", "--build", build, "--target", "cars_poc_run", "--parallel", str(args.jobs)],
                                       execute_log, args.timeout)
            if not result and os.environ.get("CARS_CPU_UNICORN"):
                result = command(["cmake","--build",build,"--target","cars_unicorn_smoke","--parallel",str(args.jobs)],execute_log,args.timeout)
                if not result:result=command([build/"cars_unicorn_smoke"],execute_log,args.timeout)
            if not result:
                env = {**os.environ, "CARS_TRACE": "1"}
                runner = [build / "cars_poc_run", args.exe.resolve(), args.dxvk_library.resolve()]
                if args.lenient_imports:
                    runner.append("--lenient-imports")
                result = command(runner,
                                 execute_log, args.timeout, cwd=args.exe.resolve().parent, env=env, capture_guest=True)
            with execute_log.open(encoding="utf-8", errors="replace") as log:
                last_calls = deque((line for line in log if line.startswith("[API] ")), maxlen=200)
            (output / "ultimas-apis.log").write_text("".join(last_calls), encoding="utf-8")
            summary.append("Modo de imports: exploratório" if args.lenient_imports else "Modo de imports: estrito")
            summary.append(f"Execução do runner: código {result}")
            status |= int(result != 0)
        else:
            reason = "Marco 0 executado em modo estático." if not args.run else "Medição incompleta ou traps presentes."
            execute_log.write_text(f"Runner não executado. {reason}\n", encoding="utf-8")
            summary.append(f"Execução: {reason}")
            status |= int(args.run)
    except (OSError, ValueError, KeyError) as error:
        summary.append(f"Falha ao preparar a medição: {error}")
        status = 1
    finally:
        (output / "resumo.txt").write_text("\n".join(summary) + "\n", encoding="utf-8")
        execute_log.touch(exist_ok=True)
    return status


def main():
    args = arguments()
    with tempfile.TemporaryDirectory(prefix="cars-bringup-") as directory:
        work = Path(directory)
        output = work / "relatorios"
        output.mkdir()
        status = analyse(args, work, output)
        destination = args.out.resolve()
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=destination.parent, prefix=".cars-bringup-", delete=False) as handle:
            temporary = Path(handle.name)
        try:
            with ZipFile(temporary, "w", ZIP_DEFLATED) as archive:
                for path in sorted(output.iterdir()):
                    archive.write(path, path.name)
            # O armazenamento compartilhado do Android pode recusar hardlinks.
            with destination.open("xb") as target:
                try:
                    with temporary.open("rb") as source:
                        shutil.copyfileobj(source, target)
                except OSError:
                    destination.unlink(missing_ok=True)
                    raise
        finally:
            temporary.unlink(missing_ok=True)
        print((output / "resumo.txt").read_text(encoding="utf-8"), end="")
        print(f"ZIP: {destination}")
        return status


if __name__ == "__main__":
    raise SystemExit(main())
