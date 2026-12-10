#!/usr/bin/env python3
"""Checks that docs/SPEC.md matches the code it describes.

  python3 tests/spec/check.py

- Chapter 3: the budget table matches tests/budget.json.
- Chapter 4: Float.ini defaults from src/config.cpp and Config in src/app.h
  match the table, and the table has no unknown keys.
- Chapter 5: the browser arguments match kBaseArgs / kSaverArgs / kVrArgs
  in src/browser.cpp.
Exits 1 (with GitHub annotations) on any mismatch.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SPEC = ROOT / 'docs' / 'SPEC.md'
errors = []


def fail(msg, line=None):
    errors.append(msg)
    loc = f' file=docs/SPEC.md,line={line}' if line else ' file=docs/SPEC.md'
    print(f'::error{loc},title=Spec mismatch::{msg}')


def chapter(text, n):
    m = re.search(rf'^## {n}\..*?$(.*?)(?=^## \d+\.|\Z)', text, re.M | re.S)
    if not m:
        fail(f'chapter {n} not found')
        return ''
    return m.group(1)


def line_of(text, needle):
    i = text.find(needle)
    return text.count('\n', 0, i) + 1 if i >= 0 else None


spec = SPEC.read_text(encoding='utf-8')

# ---- chapter 3: budgets -----------------------------------------------------
budget = json.loads((ROOT / 'tests' / 'budget.json').read_text(encoding='utf-8'))
want = {b['id']: (b['max'], b['required']) for b in budget['memory']}
want[budget['exe_kb']['id']] = (budget['exe_kb']['max'], budget['exe_kb']['required'])
rows = {}
for m in re.finditer(r'^\| (P-\d+) \|[^|]*\| ([\d,.]+)\s*[^|]*\| (必須|警告) \|$', chapter(spec, 3), re.M):
    rows[m.group(1)] = (float(m.group(2).replace(',', '')), m.group(3) == '必須')
for pid, (mx, req) in want.items():
    if pid not in rows:
        fail(f'{pid} is in tests/budget.json but not in chapter 3')
    elif rows[pid] != (float(mx), req):
        fail(f'{pid}: SPEC says {rows[pid][0]:g} ({"必須" if rows[pid][1] else "警告"}), '
             f'tests/budget.json says {mx} ({"required" if req else "warning"})', line_of(spec, f'| {pid} |'))
for pid in rows.keys() - want.keys():
    fail(f'{pid} is in chapter 3 but not in tests/budget.json', line_of(spec, f'| {pid} |'))

# ---- chapter 4: Float.ini defaults -------------------------------------------
config = (ROOT / 'src' / 'config.cpp').read_text(encoding='utf-8')
config_defaults = (ROOT / 'src' / 'app.h').read_text(encoding='utf-8').split('struct App {', 1)[0]
fields = dict(re.findall(r'\b(?:int|bool)\s+(\w+)\s*=\s*(-?\d+|true|false)\s*;', config_defaults))
code = {}
for key, default in re.findall(r'ReadInt\(L"(\w+)",\s*([^)]*)\)', config):
    default = default.split(',')[0].strip()  # ReadInt(key, default, section)
    if default.startswith('c.'):
        default = fields.get(default[2:], '')
    if default in ('true', 'false'):
        code[key] = int(default == 'true')
    elif re.fullmatch(r'-?\d+', default):
        code[key] = int(default)
    else:
        fail(f'could not read the default for Float.ini key {key}')
for k in ('X', 'Y', 'Width', 'Height'):  # window placement, saved automatically
    code.pop(k, None)
strings = set(re.findall(r'ReadStr\(L"(\w+)"', config)) - {'LastUrl'}
table = {}
for m in re.finditer(r'^\| `(\w+)` \| ([^|]*?) \|', chapter(spec, 4), re.M):
    table[m.group(1)] = m.group(2).strip()
for k, v in code.items():
    if k not in table:
        fail(f'Float.ini key {k} (default {v} in src/config.cpp) is missing from chapter 4')
    elif table[k] != str(v):
        fail(f'Float.ini key {k}: SPEC says {table[k]}, src/config.cpp says {v}', line_of(spec, f'| `{k}` |'))
for k in strings:
    if k not in table:
        fail(f'Float.ini key {k} (src/config.cpp) is missing from chapter 4')
for k in table.keys() - code.keys() - strings:
    fail(f'chapter 4 lists {k}, which src/config.cpp does not read', line_of(spec, f'| `{k}` |'))

# ---- chapter 5: browser arguments -------------------------------------------
browser = (ROOT / 'src' / 'browser.cpp').read_text(encoding='utf-8')


def cpp_args(name):
    m = re.search(rf'{name}\[\]\s*=\s*((?:\s*L"[^"]*")+)\s*;', browser)
    if not m:
        fail(f'{name} not found in src/browser.cpp')
        return []
    return ''.join(re.findall(r'L"([^"]*)"', m.group(1))).split()


blocks = [b.split() for b in re.findall(r'^```\n(.*?)^```', chapter(spec, 5), re.M | re.S)]
for i, name in enumerate(('kBaseArgs', 'kSaverArgs', 'kVrArgs', 'kVrEditionArgs')):
    got = blocks[i] if i < len(blocks) else []
    have = cpp_args(name)
    if got != have:
        fail(f'chapter 5 block {i + 1} {got} does not match {name} in src/browser.cpp {have}')

if errors:
    print(f'{len(errors)} mismatch(es) between docs/SPEC.md and the code')
    sys.exit(1)
print(f'docs/SPEC.md matches: {len(want)} budgets, {len(code) + len(strings)} ini keys, browser arguments')
