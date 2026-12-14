"""python3 tests/backend/prototype_compare.py <B 原型 pl0> <D 的 pl0>"""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("prototype", type=Path)
parser.add_argument("backend", type=Path)
args = parser.parse_args()
b, d = args.prototype.resolve(), args.backend.resolve()
root = Path(__file__).resolve().parents[2]
examples = root / "prototype/pl0-lens/examples"
cases = [
    (examples / "arithmetic.pl0", [("", "7")]),
    (examples / "nested.pl0", [("0", "0"), ("3", "6"), ("5", "15")]),
    (root / "examples/fact.pl0", [("0", "1"), ("1", "1"), ("3", "6"),
                                 ("10", "3628800"), ("11", "0")]),
]

with TemporaryDirectory() as directory:
    for source, inputs in cases:
        listing = Path(directory) / source.with_suffix(".pcode").name
        dump = subprocess.run([b, "dump", source, "--what=pcode"],
                              check=True, capture_output=True, timeout=15)
        listing.write_bytes(dump.stdout)
        for value, expected in inputs:
            for cli, cmd, path in [(b, "run", source), (d, "run", source), (d, "exec", listing)]:
                result = subprocess.run([cli, cmd, path], input=value + "\n", text=True,
                                        capture_output=True, check=True, timeout=15)
                if result.stdout.strip() != expected:
                    raise SystemExit(f"{cli} {cmd} {path.name}, input={value!r}: {result.stdout!r}")
        print(f"PASS {source.name} ({len(inputs)})")
