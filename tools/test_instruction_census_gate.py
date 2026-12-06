import json
import tempfile
from pathlib import Path
from instruction_census_gate import check
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp);c=p/"census.tsv";a=p/"known.json"
    head="section\tform\ttotal\taot_unproven\tinterpreter_unsupported\tboth_unproven\n"
    good=".text\tmov:a32:o32/reg332/imm32\t2\t0\t0\t0\n"
    gap=".text\tcpuid:a32:o32\t1\t1\t1\t1\n"
    a.write_text(json.dumps({"cases":[{"id":".text|cpuid:a32:o32","plan":"implement synthetic CPUID fallback"}]}))
    c.write_text(head+good+gap);assert check(c,a)==False
    c.write_text(head+good);assert check(c,a)==True
    c.write_text(head+good+gap+gap.replace("cpuid","rdtsc"));assert check(c,a)==True
    a.write_text('{"cases":[]}');c.write_text(head+good);assert check(c,a)==False
