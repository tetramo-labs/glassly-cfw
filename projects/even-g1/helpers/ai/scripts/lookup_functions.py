#!/usr/bin/env python3
"""
Step 2-3: Look up each function from prototype_targets.txt in the true source code (./v2.5.1).
Appends the true source file, function name, and signature to each line.
Marks functions not found with '*'.
"""

import re
import subprocess
import os

SOURCE_DIR = "/media/files/ncs/v2.5.1"
INPUT_FILE = "/media/files/ncs/prototype_targets.txt"
OUTPUT_FILE = "/media/files/ncs/prototype_targets_updated.txt"

C_RETURN_TYPES = r'(?:(?:static|inline|const|volatile|extern|unsigned|signed|short|long|void|int|char|bool|float|double|uint\d+_t|int\d+_t|size_t|ssize_t|off_t|enum|struct|union|__attribute__\s*\([^)]*\))\s+)*'

def strip_ghidra_prefix(name):
    """Strip #_, $_, ?_ prefixes in any combination to get the true C name."""
    while True:
        if name.startswith('#_'):
            name = name[2:]
        elif name.startswith('$_'):
            name = name[2:]
        elif name.startswith('?_'):
            name = name[2:]
        else:
            break
    return name


def find_function_in_source(func_name):
    """
    Grep for func_name in source, then identify actual C function signatures.
    Returns list of (filepath, line_number, signature) tuples.
    """
    try:
        result = subprocess.run(
            ['rg', '-n', '--no-heading', '-t', 'c', '-t', 'h',
             rf'\b{re.escape(func_name)}\b', SOURCE_DIR],
            capture_output=True, text=True, timeout=30
        )
    except subprocess.TimeoutExpired:
        return []

    if not result.stdout.strip():
        return []

    candidates = []
    lines_by_file = {}

    for line in result.stdout.strip().split('\n'):
        match = re.match(r'^(.+?):(\d+):(.+)$', line)
        if not match:
            continue
        filepath, linenum, content = match.group(1), int(match.group(2)), match.group(3)
        if filepath not in lines_by_file:
            lines_by_file[filepath] = []
        lines_by_file[filepath].append((linenum, content))

    for filepath, file_lines in lines_by_file.items():
        for linenum, content in file_lines:
            sig = try_extract_signature(filepath, linenum, content, func_name)
            if sig:
                candidates.append((filepath, linenum, sig))

    def sort_key(c):
        is_header = 1 if c[0].endswith('.h') else 2
        return (is_header, len(c[0]))

    candidates.sort(key=sort_key)
    return candidates


def try_extract_signature(filepath, linenum, content, func_name):
    """
    Try to extract a full C function signature from the given line.
    Handles multi-line signatures by reading subsequent lines if needed.
    """
    content = content.strip()

    if content.startswith('//') or content.startswith('/*') or content.startswith('*'):
        return None
    if content.startswith('#'):
        return None

    pattern = rf'\b{re.escape(func_name)}\s*\('
    if not re.search(pattern, content):
        return None

    before_name = content[:content.index(func_name)].strip()

    if not before_name:
        prev_content = read_line(filepath, linenum - 1) if linenum > 1 else None
        if prev_content:
            prev_stripped = prev_content.strip()
            if prev_stripped and not prev_stripped.startswith('#') and not prev_stripped.startswith('//'):
                combined = prev_stripped + ' ' + content
                return try_extract_from_combined(combined, func_name)
        return None

    type_words = re.findall(r'\b\w+\b', before_name)
    if not type_words:
        return None

    non_type_indicators = {'if', 'while', 'for', 'switch', 'return', 'case', 'sizeof', 'typeof', '=', 'goto'}
    if any(w in non_type_indicators for w in type_words):
        return None

    return extract_full_sig(filepath, linenum, content, func_name)


def extract_full_sig(filepath, linenum, content, func_name):
    """Extract the complete function signature, handling multi-line params."""
    full_text = content.strip()

    paren_depth = 0
    found_open = False
    for ch in full_text:
        if ch == '(':
            paren_depth += 1
            found_open = True
        elif ch == ')':
            paren_depth -= 1
            if found_open and paren_depth == 0:
                break

    if paren_depth > 0:
        max_extra_lines = 15
        for i in range(1, max_extra_lines + 1):
            next_line = read_line(filepath, linenum + i)
            if next_line is None:
                break
            full_text += ' ' + next_line.strip()
            for ch in next_line:
                if ch == '(':
                    paren_depth += 1
                elif ch == ')':
                    paren_depth -= 1
                    if paren_depth == 0:
                        break
            if paren_depth == 0:
                break

    if paren_depth != 0:
        return None

    sig_match = re.search(
        rf'^(.*?\b{re.escape(func_name)}\s*\()',
        full_text
    )
    if not sig_match:
        return None

    start = 0
    open_pos = sig_match.end() - 1
    depth = 1
    pos = open_pos + 1
    while pos < len(full_text) and depth > 0:
        if full_text[pos] == '(':
            depth += 1
        elif full_text[pos] == ')':
            depth -= 1
        pos += 1

    if depth != 0:
        return None

    sig = full_text[start:pos].strip()

    sig = re.sub(r'\s*\{.*$', '', sig)
    sig = re.sub(r'\s+', ' ', sig).strip()

    if not re.search(rf'\b{re.escape(func_name)}\s*\(.*\)', sig):
        return None

    return sig + ';'


def try_extract_from_combined(combined, func_name):
    """Try to extract signature from combined (multi-line) text."""
    combined = re.sub(r'\s+', ' ', combined).strip()
    pattern = rf'\b{re.escape(func_name)}\s*\('
    if not re.search(pattern, combined):
        return None

    before_name = combined[:combined.index(func_name)].strip()
    type_words = re.findall(r'\b\w+\b', before_name)
    if not type_words:
        return None

    sig_match = re.search(rf'^(.*?\b{re.escape(func_name)}\s*\(.*?\))', combined)
    if sig_match:
        sig = sig_match.group(1).strip()
        sig = re.sub(r'\s*\{.*$', '', sig)
        sig = re.sub(r'\s+', ' ', sig).strip()
        return sig + ';'
    return None


_line_cache = {}

def read_line(filepath, linenum):
    """Read a specific line from a file (1-indexed). Caches files."""
    if filepath not in _line_cache:
        try:
            with open(filepath, 'r', errors='replace') as f:
                _line_cache[filepath] = f.readlines()
        except:
            return None
    lines = _line_cache[filepath]
    if 1 <= linenum <= len(lines):
        return lines[linenum - 1]
    return None


def main():
    with open(INPUT_FILE, 'r') as f:
        lines = f.readlines()

    total = len(lines)
    found = 0
    not_found = 0
    output_lines = []

    for i, line in enumerate(lines):
        line = line.strip()
        if not line:
            continue

        parts = [p.strip() for p in line.split('|')]
        if len(parts) < 3:
            output_lines.append(line + ' | * | * | *')
            not_found += 1
            continue

        addr, ghidra_name, ghidra_sig = parts[0], parts[1], parts[2]
        true_name = strip_ghidra_prefix(ghidra_name)

        candidates = find_function_in_source(true_name)

        if candidates:
            filepath, linenum, sig = candidates[0]
            rel_path = filepath
            if filepath.startswith('/media/files/ncs/'):
                rel_path = filepath[len('/media/files/ncs/'):]
            output_lines.append(f"{addr} | {ghidra_name} | {ghidra_sig} | {rel_path}:{linenum} | {true_name} | {sig}")
            found += 1
        else:
            output_lines.append(f"{addr} | {ghidra_name} | {ghidra_sig} | * | {true_name} | *")
            not_found += 1

        if (i + 1) % 200 == 0:
            print(f"  Progress: {i+1}/{total} (found: {found}, missing: {not_found})")

    with open(OUTPUT_FILE, 'w') as f:
        for ol in output_lines:
            f.write(ol + '\n')

    print(f"\nDone. Total: {total}, Found: {found}, Missing: {not_found}")
    print(f"Output written to {OUTPUT_FILE}")


if __name__ == '__main__':
    main()
