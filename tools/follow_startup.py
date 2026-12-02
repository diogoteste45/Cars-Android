"""Reexecuta o bringup de um PE com destinos estáticos confirmados pelo log."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
from zipfile import ZipFile

TARGET = re.compile(
    r"\[CARS\] Alvo indireto (0x[0-9a-f]+) desde (0x[0-9a-f]+), "
    r"seção ([^,\n]+), bytes divergentes do PE=0/([1-9][0-9]*)"
)
TRAP = re.compile(r"\[ERRO\] Instrução x86 não implementada: .*? em (\d+)\s*$", re.M)
SEEDS = re.compile(r"^(functions_va\s*=\s*)\[([^\]]*)\]", re.M)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command or args.rounds < 1 or args.out.exists():
        parser.error("informe comando, rodadas positivas e um ZIP novo")
    source = args.config.read_text(encoding="utf-8")
    if not SEEDS.search(source):
        parser.error("o TOML deve declarar functions_va")
    report = ["rodada\tcódigo\talvo\torigem\tseção"]
    with tempfile.TemporaryDirectory(prefix="cars-follow-") as directory:
        work = Path(directory)
        config = work / "discovery.toml"
        for index in range(1, args.rounds + 1):
            config.write_text(source, encoding="utf-8")
            archive = args.out.with_name(f"{args.out.stem}-{index}{args.out.suffix}")
            child = subprocess.run([*command, "--config", str(config), "--out", str(archive)])
            if not archive.exists():
                return child.returncode or 1
            with ZipFile(archive) as bundle:
                run_log = bundle.read("execucao.log").decode("utf-8", errors="replace")
                print("\n".join(run_log.splitlines()[-30:]), flush=True)
                errors = TRAP.findall(run_log)
                if errors and "instrucoes_nao_suportadas.txt" in bundle.namelist():
                    address = f" | 0x{int(errors[-1]):08X} | ".encode()
                    with bundle.open("instrucoes_nao_suportadas.txt") as inventory:
                        for row in inventory:
                            if address in row:
                                print("[CARS] Forma no inventário: " + row.decode("utf-8", errors="replace").strip(), flush=True)
                                break
            confirmed = list(TARGET.finditer(run_log))
            target = confirmed[-1] if confirmed else None
            summary = f"{index}\t{child.returncode}"
            if target:
                summary += f"\t{target[1]}\t{target[2]}\t{target[3]}"
            report.append(summary)
            # Um trap de instrução ou de API é definitivo para esta rodada.
            if child.returncode != 1 or not target or index == args.rounds:
                break
            # O código do runner é expresso separadamente do status final do script.
            if not re.search(r"\[ERRO\] Instrução x86 não implementada: alvo indireto sem implementação em \d+", run_log):
                break
            current = SEEDS.search(source)
            value = int(target[1], 16)
            existing = {int(item.strip(), 0) for item in current[2].split(",") if item.strip()}
            if value in existing:
                break
            listing = current[2].strip().rstrip(",")
            new_list = f"{listing}, 0x{value:08X}" if listing else f"0x{value:08X}"
            source = source[:current.start(2)] + new_list + source[current.end(2):]
            print(f"[CARS] Rodada {index}: próxima semente 0x{value:08X}", flush=True)
        with ZipFile(archive, "a") as bundle:
            bundle.writestr("rodadas.tsv", "\n".join(report) + "\n")
            bundle.writestr("descoberta-final.toml", config.read_text(encoding="utf-8"))
        archive.replace(args.out)
        return child.returncode


if __name__ == "__main__":
    raise SystemExit(main())
