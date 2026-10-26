#!/usr/bin/env python3
"""Decode the command words a hang report dumps ([dk] work N, slot S, ...: first W words) into Maxwell methods.

The method names come from deko3d's own tables (source/maxwell/engine_*.def), so this needs a deko3d checkout:

    tools/decode_dk_commands.py --deko3d <deko3d checkout> log.txt

Subchannels as deko3d binds them (maxwell/helpers.h): 0 3D, 1 compute, 2 inline-to-memory, 3 2D, 4 copy, 6 host
(GPFIFO). A method header is SEC_OP (bits 29-31), count (16-28), subchannel (13-15), method address / 4 (0-12).
"""

import argparse
import re
from pathlib import Path

SUBCANALES = {0: "3d", 1: "compute", 2: "inline", 3: "2d", 4: "copy", 6: "gpfifo"}


def leer_def(ruta: Path) -> dict[int, str]:
    """Method address (in words) -> name. Struct arrays ("array[N] (" with fields and a "next" stride) are
    expanded per element and field; bit fields and enums are skipped."""
    metodos = {}
    lineas = ruta.read_text().splitlines()
    i = 0
    while i < len(lineas):
        m = re.match(r"(0x[0-9a-fA-F]+)\s+(\w+)(.*)$", lineas[i])  # top level only: no indentation
        i += 1
        if not m:
            continue
        base, nombre, resto = int(m.group(1), 16), m.group(2), m.group(3)
        a = re.match(r"\s*array\s*\[\s*(0x[0-9a-fA-F]+|\d+)\s*\]", resto)
        cuenta = int(a.group(1), 0) if a else 1
        anchura = 2 if re.search(r"\biova\b", resto) else 1
        abre = resto.count("(") - resto.count(")")
        campos, paso = [], 1
        if a and abre > 0:
            # A struct: its direct fields (one tab deep) and its "next" (the element stride).
            profundidad = abre
            while i < len(lineas) and profundidad > 0:
                l = lineas[i]
                i += 1
                c = re.match(r"\t(0x[0-9a-fA-F]+)\s+(\w+)(.*)$", l)
                if c and profundidad == 1:
                    if c.group(2) == "next":
                        paso = int(c.group(1), 16)
                    else:
                        campos.append((int(c.group(1), 16), c.group(2), 2 if re.search(r"\biova\b", c.group(3)) else 1))
                profundidad += l.count("(") - l.count(")")
        elif abre > 0:
            profundidad = abre
            while i < len(lineas) and profundidad > 0:
                profundidad += lineas[i].count("(") - lineas[i].count(")")
                i += 1
        for e in range(cuenta):
            if campos:
                for off, campo, w in campos:
                    for k in range(w):
                        metodos.setdefault(base + e * paso + off + k, f"{nombre}[{e}].{campo}" + (f"+{k}" if k else ""))
            else:
                for k in range(anchura):
                    nom = nombre if cuenta == 1 else f"{nombre}[{e}]"
                    metodos.setdefault(base + e * anchura + k, nom + (f"+{k}" if k else ""))
    return metodos


def tablas(deko3d: Path) -> dict[int, dict[int, str]]:
    d = deko3d / "source" / "maxwell"
    archivos = {0: "engine_3d.def", 1: "engine_compute.def", 2: "engine_inline.def", 3: "engine_2d.def",
                4: "engine_copy.def", 6: "engine_gpfifo.def"}
    return {s: leer_def(d / a) for s, a in archivos.items() if (d / a).exists()}


def bloques(texto: str):
    """Yields (title, words) for each dumped block of the report."""
    titulo, palabras = None, []
    for linea in texto.splitlines():
        m = re.search(r"\[dk\] (work \d+, slot \d+, [^:]+: GPU address \w+.*?)first \d+ words:", linea)
        if m:
            if titulo:
                yield titulo, palabras
            titulo, palabras = m.group(1), []
            continue
        m = re.search(r"\[dk\]\s+[0-9A-F]{4}:((?: [0-9A-F]{8})+)\s*$", linea)
        if m and titulo:
            palabras += [int(w, 16) for w in m.group(1).split()]
    if titulo:
        yield titulo, palabras


def decodificar(palabras: list[int], t: dict[int, dict[int, str]]):
    i = 0
    while i < len(palabras):
        h = palabras[i]
        op = h >> 29
        sub = (h >> 13) & 7
        metodo = h & 0x1FFF
        cuenta = (h >> 16) & 0x1FFF
        motor = SUBCANALES.get(sub, f"sub{sub}")
        nombres = t.get(sub, {})
        if h == 0:
            print(f"  {i:04X}: 00000000")
            i += 1
            continue
        if op == 4:  # immediate: the count field is the value
            print(f"  {i:04X}: {h:08X}  {motor}.{nombres.get(metodo, hex(metodo))} = {cuenta:#x} (inline)")
            i += 1
            continue
        if op not in (1, 3, 5):
            print(f"  {i:04X}: {h:08X}  ?? not a method header (op {op})")
            i += 1
            continue
        clase = {1: "incr", 3: "nonincr", 5: "incr-once"}[op]
        print(f"  {i:04X}: {h:08X}  {motor} {clase} x{cuenta}")
        for k in range(cuenta):
            if i + 1 + k >= len(palabras):
                print("        (dump ends)")
                return
            m = metodo + (k if op == 1 else (0 if op == 3 else min(k, 1)))
            print(f"        {palabras[i + 1 + k]:08X}  {nombres.get(m, hex(m))}")
        i += 1 + cuenta


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--deko3d", type=Path, required=True)
    p.add_argument("log", type=Path)
    a = p.parse_args()
    t = tablas(a.deko3d)
    for titulo, palabras in bloques(a.log.read_text(errors="replace")):
        print(titulo)
        decodificar(palabras, t)
        print()


if __name__ == "__main__":
    main()
