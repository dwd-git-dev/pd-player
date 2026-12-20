#!/usr/bin/env python3
"""Checks runtime/ (the code that would ship in the pack) against the unit rules:
no floating point, no allocation or string library calls, no 64-bit integers,
no division or remainder at all (a constant divisor such as / 10 still becomes
a libgcc helper call on the Blackfin; only the build-time sizeof ratio is allowed).
Run: python tools/check_rules.py
"""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "runtime"
BAD_WORDS = ["float", "double", "malloc", "calloc", "realloc", "free", "memcpy",
             "memmove", "memset", "printf", "new", "delete", "int64_t", "uint64_t",
             "__int128", "size_t", "vector", "string", "static_cast", "reinterpret_cast"]

def strip(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    text = re.sub(r'"(\\.|[^"\\])*"', '""', text)
    text = re.sub(r"'(\\.|[^'\\])'", "''", text)
    return text

def main():
    problems = []
    for path in sorted(list(ROOT.glob("*.h")) + list(ROOT.glob("*.cpp"))):
        raw = path.read_text(encoding="utf-8")
        code = strip(raw)
        for word in BAD_WORDS:
            for m in re.finditer(r"\b%s\b" % re.escape(word), code):
                line = code.count("\n", 0, m.start()) + 1
                problems.append("%s:%d: forbidden token '%s'" % (path.name, line, word))
        for m in re.finditer(r"(?<![/*])[/%]=?", code):
            rest = code[m.end():].lstrip()
            if m.end() < len(code) and code[m.end()] in "/*=":
                continue
            before = code[:m.start()].rstrip()
            if (m.group(0) == "/" and re.search(r"sizeof\s*\([^()]*\)$", before)
                    and re.match(r"sizeof\s*\(", rest)):
                continue
            line = code.count("\n", 0, m.start()) + 1
            problems.append("%s:%d: '%s' is not allowed (no division or remainder in runtime/)" % (path.name, line, m.group(0)))
    if problems:
        print("\n".join(problems))
        print("%d problem(s)" % len(problems))
        return 1
    print("runtime/: %d files, no forbidden constructs found" % len(list(ROOT.glob("*.h")) + list(ROOT.glob("*.cpp"))))
    return 0

if __name__ == "__main__":
    sys.exit(main())
