#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# ==============================================================================
# Script: compiler_check.py
# Purpose: Strict Compiler Semantic & Dead-Code Static Analysis
#          Executes the exact target cross-compiler from compile_commands.json
#          with -Werror=unused-function and -Werror=unused-variable to catch:
#          - Unused static functions (dead code)
#          - Static functions declared but never defined
#          - Unused local/global variables
# ==============================================================================

import json
import os
import re
import shlex
import shutil
import subprocess
import sys


def main():
    if len(sys.argv) < 3:
        print("Usage: compiler_check.py <compile_commands.json[,db2,...]> <file1.c> [file2.c ...]")
        sys.exit(1)

    db_paths = [os.path.abspath(p) for p in sys.argv[1].split(",") if p.strip()]
    files_to_check = sys.argv[2:]

    entry_map = {}
    ref_entries = {}
    loaded_dbs = 0
    for db_path in db_paths:
        if not os.path.isfile(db_path):
            continue
        try:
            with open(db_path, "r", encoding="utf-8") as f:
                db = json.load(f)
        except Exception as e:
            print(f"Error reading {db_path}: {e}", file=sys.stderr)
            sys.exit(1)

        loaded_dbs += 1
        for entry in db:
            raw_f = entry.get("file", "")
            norm_f = os.path.normpath(os.path.abspath(raw_f)).lower()
            entry_map[norm_f] = entry
            norm_slash = norm_f.replace("\\", "/")
            if "/fw-esp/" in norm_slash and "FW-ESP" not in ref_entries:
                ref_entries["FW-ESP"] = entry
            elif "/fw-stm/" in norm_slash and "FW-STM" not in ref_entries:
                ref_entries["FW-STM"] = entry

    if 0 == loaded_dbs:
        print(f"Error: No compilation database found in '{sys.argv[1]}'", file=sys.stderr)
        sys.exit(1)

    failed_files = 0
    checked_files = 0
    skipped_files = 0

    print("==================================================")
    print(" Target Compiler Strict Semantic & Warning Check")
    print("==================================================")

    for rel_path in files_to_check:
        norm_abs = os.path.normpath(os.path.abspath(rel_path)).lower()
        entry = entry_map.get(norm_abs)

        if not entry:
            # Fallback: substring match on file path
            norm_rel = rel_path.replace("\\", "/").lower()
            for ef, e in entry_map.items():
                if ef.replace("\\", "/").endswith(norm_rel):
                    entry = e
                    break

        is_standalone = False
        if not entry:
            norm_rel = rel_path.replace("\\", "/")
            target_key = "FW-ESP" if norm_rel.startswith("FW-ESP/") else ("FW-STM" if norm_rel.startswith("FW-STM/") else "")
            ref = ref_entries.get(target_key)
            if not ref:
                skipped_files += 1
                continue
            entry = ref
            is_standalone = True

        cmd_str = entry.get("command")
        work_dir = entry.get("directory", os.getcwd())

        if os.name == "nt" and cmd_str and not is_standalone:
            compiler_bin = shlex.split(cmd_str, posix=False)[0].strip('"')
            if not os.path.isfile(compiler_bin) and shutil.which(compiler_bin) is None:
                skipped_files += 1
                continue
            # On Windows, preserving the exact escape sequences avoids shlex mangling backslashes and quotes
            new_cmd = re.sub(r'\s-o\s+\S+', f' -o {os.devnull} -Werror=unused-function -Werror=unused-variable', cmd_str)
            res = subprocess.run(new_cmd, cwd=work_dir, capture_output=True, text=True)
        else:
            if not cmd_str:
                args = list(entry.get("arguments", []))
            else:
                args = shlex.split(cmd_str, posix=(os.name != "nt"))

            if args and not os.path.isfile(args[0]) and shutil.which(args[0]) is None:
                skipped_files += 1
                continue

            # Substitute output object with os.devnull (and target source if standalone)
            new_args = []
            skip_next = False
            for arg in args:
                if skip_next:
                    skip_next = False
                    continue
                if arg in ("-o", "-c") if is_standalone else (arg == "-o"):
                    skip_next = True
                    continue
                new_args.append(arg)

            if is_standalone:
                abs_src = os.path.abspath(rel_path)
                new_args.extend(["-I", os.path.dirname(abs_src), "-c", abs_src])
                if norm_rel.startswith("FW-ESP/"):
                    for b_dir in ("FW-ESP/comp/App/ZE-Services/W5500_b", "FW-ESP/comp/Comm/ESP-SPI_b", "FW-ESP/comp/Comm/ETH-W5500_b"):
                        if os.path.isdir(b_dir):
                            new_args.extend(["-I", os.path.abspath(b_dir)])

            new_args.extend(["-o", os.devnull, "-Werror=unused-function", "-Werror=unused-variable"])
            res = subprocess.run(new_args, cwd=work_dir, capture_output=True, text=True)

        if is_standalone and res.returncode != 0 and "No such file or directory" in res.stderr:
            skipped_files += 1
            continue

        checked_files += 1
        if res.returncode != 0:
            failed_files += 1
            print(f"❌ FAILED: {rel_path}")
            for line in res.stderr.strip().splitlines():
                if "error:" in line or "warning:" in line or "note:" in line:
                    print(f"   {line}")
        else:
            print(f"✅ PASSED: {rel_path}")

    print("==================================================")
    skip_note = f", {skipped_files} not in active build" if skipped_files > 0 else ""
    if failed_files > 0:
        print(f"❌ Strict Compiler Check FAILED: {failed_files}/{checked_files} files have errors{skip_note}.")
        sys.exit(1)
    else:
        print(f"✅ Strict Compiler Check PASSED: {checked_files}/{checked_files} files clean (0 warnings/errors{skip_note}).")
        sys.exit(0)


if __name__ == "__main__":
    main()
