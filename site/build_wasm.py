#!/usr/bin/env python3
"""Compile Astra to WebAssembly for the website's Decompile page.

Needs Emscripten (em++ on PATH, or --emsdk pointing at an emsdk checkout).
Writes astra.js and astra.wasm to artifacts/site-wasm/, where build.py
picks them up. The library builds without any Luau checkout.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parent.parent
SOURCES = [
    "src/api/Decompiler.cpp", "src/api/Options.cpp", "src/bytecode/Bytecode.cpp",
    "src/analysis/ControlFlow.cpp", "src/analysis/Exports.cpp",
    *sorted(str(path.relative_to(ROOT)).replace("\\", "/") for path in (ROOT / "src/reconstruction").glob("*.cpp")),
    "site/wasm/Bindings.cpp",
]
INCLUDES = ["include", "src/bytecode", "src/analysis", "src/reconstruction"]
FLAGS = ["-std=c++20", "-O2", "-fwasm-exceptions", "-DNDEBUG"]


def find_compiler(emsdk: Path | None) -> list[str]:
    if emsdk:
        os.environ.setdefault("EM_CONFIG", str(emsdk / ".emscripten"))
        for name in ("em++.exe", "em++.bat", "em++"):
            candidate = emsdk / "upstream" / "emscripten" / name
            if candidate.is_file():
                return [str(candidate)]
    found = shutil.which("em++")
    if not found:
        sys.exit("em++ not found: install Emscripten or pass --emsdk")
    return [found]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emsdk", type=Path, help="emsdk checkout (default: em++ on PATH)")
    parser.add_argument("--output", type=Path, default=ROOT / "artifacts" / "site-wasm")
    arguments = parser.parse_args()
    compiler = find_compiler(arguments.emsdk)
    objects = ROOT / "artifacts" / "site-wasm-obj"
    objects.mkdir(parents=True, exist_ok=True)
    arguments.output.mkdir(parents=True, exist_ok=True)
    includes = [f"-I{ROOT / path}" for path in INCLUDES]

    def compile_one(source: str) -> Path:
        target = objects / (source.replace("/", "_") + ".o")
        subprocess.run([*compiler, "-c", str(ROOT / source), "-o", str(target), *FLAGS, *includes], check=True)
        return target

    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        built = list(pool.map(compile_one, SOURCES))
    subprocess.run([
        *compiler, *map(str, built), *FLAGS, "-lembind",
        "-sMODULARIZE=1", "-sEXPORT_ES6=1", "-sEXPORT_NAME=createAstra", "-sENVIRONMENT=web",
        "-sALLOW_MEMORY_GROWTH=1", "-sSTACK_SIZE=8MB",
        "-o", str(arguments.output / "astra.js"),
    ], check=True)
    for name in ("astra.js", "astra.wasm"):
        print(f"{name}: {(arguments.output / name).stat().st_size:,} bytes")


if __name__ == "__main__":
    main()
