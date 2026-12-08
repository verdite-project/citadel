#!/usr/bin/env python3
"""The byte-offset check: no game code the PC compiles finds a typed value by a byte count the PS2 fixed.

The decompiled code often reaches a field or an array element by casting a pointer to bytes and adding
a number: `*(ImageSlot **)((s8 *)slots + slot * 4)`, `*(u16 *)((u8 *)o + 0x94)`. The number is the
PS2's layout, where a pointer is 4 bytes. On the PC a pointer is 8, so any struct holding one grows,
and the number then points at the wrong bytes: a torn pointer and a crash, with no compiler warning.
(The Weapon L crash in Ui_LoadItemImageSmall was one.)

Flagged, in the preprocessed PC build (so code under `#if PLATFORM_PS2` is not looked at):

  literal   a cast to a typed pointer of `(byte or integer cast of a pointer) +/- N`, where the amount
            holds a number (`slot * 4`, `<< 2`, `+ 0x90`) and no sizeof.
  stepped   the same with a variable amount that the function steps by a number (`off += 0x40`).
  copy      memset/memcpy/memmove/bzero of a struct holding a pointer, by a number of bytes
            (`memset(&item_mdl_load, 0, 0x1C)`): the struct grew, so the copy stops short (or, for a
            smaller one, runs past) and can leave half a pointer behind.

Not flagged: amounts built from sizeof/offsetof (right on both machines), and amounts read from the
data itself (`chunk + chunk->size`): those walk disc formats, whose structs tools/layout_check.py keeps
at the PS2's layout.

Fix a finding with the field or the array index (`slots[slot]`, `o->inst->emitters[n]`), or sizeof;
keep the PS2's line under `#if PLATFORM_PS2` if matching needs it.

Needs clang-query and a configured build's compile_commands.json (any preset; clang's own is best).
Usage: tools/offset_check.py [--build out/linux-clang] [-j N]
"""
import argparse
import concurrent.futures
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent

# A pointer (or array) cast to bytes or to an integer: the start of byte arithmetic.
BYTE_BASE = (
    "cStyleCastExpr(anyOf(hasDestinationType(pointerType(pointee(isAnyCharacter()))), "
    "hasDestinationType(isInteger())), "
    "hasSourceExpression(ignoringParenImpCasts(expr(anyOf(hasType(pointerType()), hasType(arrayType()))))))"
)
NONZERO = "integerLiteral(unless(equals(0)))"
NO_SIZEOF = "unless(hasDescendant(unaryExprOrTypeTraitExpr()))"
HOLDS_POINTER = ("recordType(hasDeclaration(recordDecl(hasDescendant(fieldDecl(anyOf(hasType(pointerType()), "
                 "hasType(arrayType(hasElementType(pointerType())))))))))")
TYPED_POINTER = "hasDestinationType(pointerType(unless(pointee(isAnyCharacter())), unless(pointee(voidType()))))"


def byte_address(amount: str) -> str:
    return (f"binaryOperator(hasAnyOperatorName(\"+\",\"-\"), hasEitherOperand(ignoringParenImpCasts({BYTE_BASE})), "
            f"{NO_SIZEOF}, hasEitherOperand(ignoringParenImpCasts({amount})))")


def cast_of(addr: str) -> str:
    return f"cStyleCastExpr({TYPED_POINTER}, hasSourceExpression(ignoringParenImpCasts({addr})))"


QUERY = "\n".join([
    "set output diag",
    "set bind-root false",
    # literal: the amount is a number or an expression with one in it
    "m " + cast_of(byte_address(f"anyOf({NONZERO}, binaryOperator(hasDescendant({NONZERO})))")) + ".bind(\"literal\")",
    # a variable amount; its declaration is bound so `step` can be joined to it
    "m " + cast_of(byte_address("declRefExpr(to(varDecl(hasLocalStorage()).bind(\"var\")))")) + ".bind(\"offset_use\")",
    # a local stepped by a number: off += 0x40, off -= 4, off = off + 0x40
    "m binaryOperator(anyOf(hasAnyOperatorName(\"+=\",\"-=\"), "
    "allOf(hasOperatorName(\"=\"), hasRHS(ignoringParenImpCasts(binaryOperator(hasAnyOperatorName(\"+\",\"-\"), "
    f"hasEitherOperand(ignoringParenImpCasts({NONZERO}))))))), "
    "hasLHS(ignoringParenImpCasts(declRefExpr(to(varDecl(hasLocalStorage()).bind(\"var\"))))), "
    f"{NO_SIZEOF}, unless(hasRHS(ignoringParenImpCasts({BYTE_BASE}))), "
    f"anyOf(hasRHS(ignoringParenImpCasts({NONZERO})), hasOperatorName(\"=\"))).bind(\"step\")",
    # copy: a struct (or array of them) that holds a pointer, copied or cleared by a number of bytes
    "m callExpr(callee(functionDecl(hasAnyName(\"memset\",\"memcpy\",\"memmove\",\"bzero\",\"bcopy\",\"memcmp\"))), "
    f"hasAnyArgument(ignoringParenImpCasts(expr(anyOf(hasType(pointerType(pointee(hasCanonicalType({HOLDS_POINTER})))), "
    f"hasType(arrayType(hasElementType(hasCanonicalType({HOLDS_POINTER})))))))), "
    f"hasAnyArgument(ignoringParenImpCasts({NONZERO}))).bind(\"copy\")",
])

BIND = re.compile(r"^(?P<file>.+?):(?P<line>\d+):(?P<col>\d+): note: \"(?P<name>\w+)\" binds here")


def decomp_sources(build: pathlib.Path) -> list[str]:
    db = build / "compile_commands.json"
    if not db.exists():
        sys.exit(f"{db} is missing: configure the build first (cmake --preset ...)")
    entries = json.loads(db.read_text())
    return sorted({e["file"] for e in entries if "/decomp_src/src/" in e["file"].replace("\\", "/")})


def find_clang_query() -> str:
    """clang-query, or the newest versioned one (Ubuntu's clang-query-18)."""
    if shutil.which("clang-query"):
        return "clang-query"
    versioned = []
    for d in os.environ.get("PATH", "").split(os.pathsep):
        for p in pathlib.Path(d).glob("clang-query-[0-9]*") if os.path.isdir(d) else []:
            versioned.append((int(p.name.rsplit("-", 1)[1]), str(p)))
    if not versioned:
        sys.exit("clang-query is not installed (Fedora: clang-tools-extra, Ubuntu: clang-tools)")
    return max(versioned)[1]


def run_query(clang_query: str, build: pathlib.Path, query_file: str, files: list[str]) -> list[dict]:
    """Every match as {binding name: (file, line, col)}, in clang-query's order."""
    result = subprocess.run([clang_query, "-p", str(build), "-f", query_file, *files],
                            capture_output=True, text=True)
    errors = [l for l in result.stderr.splitlines() if "error:" in l]
    if result.returncode != 0 or errors:
        sys.exit("clang-query failed:\n" + "\n".join(errors[:20] or [result.stderr[-4000:]]))
    matches, current = [], {}
    for line in result.stdout.splitlines():
        if line.startswith("Match #"):
            if current:
                matches.append(current)
            current = {}
            continue
        m = BIND.match(line)
        if m:
            current[m["name"]] = (os.path.normpath(m["file"]), int(m["line"]), int(m["col"]))
    if current:
        matches.append(current)
    return matches


def source_line(path: str, line: int) -> str:
    try:
        return pathlib.Path(path).read_text(errors="replace").splitlines()[line - 1].strip()
    except (OSError, IndexError):
        return ""


def short(path: str) -> str:
    p = path.replace("\\", "/")
    return p.split("/decomp_src/", 1)[1] if "/decomp_src/" in p else p


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build", default=str(ROOT / "out" / "linux-clang"), type=pathlib.Path)
    ap.add_argument("-j", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    clang_query = find_clang_query()

    files = decomp_sources(args.build)
    if not files:
        sys.exit(f"no decomp sources in {args.build}/compile_commands.json")

    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as q:
        q.write(QUERY + "\n")
    try:
        chunks = [files[i::args.j] for i in range(args.j) if files[i::args.j]]
        matches = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=len(chunks)) as pool:
            for part in pool.map(lambda c: run_query(clang_query, args.build, q.name, c), chunks):
                matches += part
    finally:
        os.unlink(q.name)

    stepped_vars = {m["var"] for m in matches if "step" in m}
    findings = set()
    for m in matches:
        if "literal" in m:
            findings.add(("literal", m["literal"]))
        elif "copy" in m:
            findings.add(("copy", m["copy"]))
        elif "offset_use" in m and m["var"] in stepped_vars:
            findings.add(("stepped", m["offset_use"]))

    for kind, (path, line, col) in sorted(findings, key=lambda f: f[1]):
        print(f"{short(path)}:{line}:{col}: {kind}: {source_line(path, line)}")
    print(f"offset_check: {len(files)} files, {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
