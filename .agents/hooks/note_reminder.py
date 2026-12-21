#!/usr/bin/env python3
"""
Antigravity Stop hook ("polytail") for ZonalECU-FWv2.

Checks whether code, script, or config files were modified in the working tree
without touching NoteWhileFixing.md. If so, prompts the agent once per turn
(via continuationActive guard) to verify the Post-Task Checklist in GEMINI.md.
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


WATCHED_EXTENSIONS = {
    ".c",
    ".h",
    ".cpp",
    ".hpp",
    ".py",
    ".sh",
    ".ps1",
    ".yml",
    ".yaml",
    ".cmake",
}
WATCHED_FILENAMES = {"CMakeLists.txt", "Kconfig", "sdkconfig.defaults", "partitions.csv"}


def is_watched_path(rel_path: str) -> bool:
    """Return True if path is a source, script, or build/config file."""
    p = Path(rel_path)
    return p.suffix.lower() in WATCHED_EXTENSIONS or p.name in WATCHED_FILENAMES


def main() -> int:
    """Evaluate Stop hook payload and emit JSON decision on stdout."""
    try:
        payload = json.load(sys.stdin)
    except Exception:
        print("{}")
        return 0

    # Only check on normal turn completion, and never loop if already continued once.
    if (
        payload.get("terminationReason") != "NO_TOOL_CALL"
        or payload.get("continuationActive")
        or int(payload.get("executionNum") or 0) > 0
    ):
        print("{}")
        return 0

    conv_id = str(payload.get("conversationId") or "default")
    turn_key = hashlib.sha256(
        f"{conv_id}:{payload.get('lastUserInput', '')}".encode("utf-8")
    ).hexdigest()[:16]
    marker = Path(tempfile.gettempdir()) / f"polytail_stop_{turn_key}"
    if marker.exists():
        print("{}")
        return 0

    workspace_paths = payload.get("workspacePaths") or []
    repo_dir = payload.get("cwd") or (workspace_paths[0] if workspace_paths else "")
    if not repo_dir:
        print("{}")
        return 0

    res = subprocess.run(
        ["git", "-C", repo_dir, "status", "--porcelain"],
        capture_output=True,
        text=True,
        check=False,
    )
    if res.returncode != 0 or not res.stdout.strip():
        print("{}")
        return 0

    changed_paths: list[str] = []
    for line in res.stdout.splitlines():
        if len(line) < 4:
            continue
        raw_path = line[3:].strip()
        if " -> " in raw_path:
            raw_path = raw_path.split(" -> ", 1)[1].strip()
        changed_paths.append(raw_path.strip('"'))

    has_code_changes = any(is_watched_path(p) for p in changed_paths)
    note_updated = any(Path(p).name == "NoteWhileFixing.md" for p in changed_paths)

    if has_code_changes and not note_updated:
        marker.touch()
        print(
            json.dumps(
                {
                    "decision": "continue",
                    "reason": (
                        "[Polytail Reminder] Code/script/config changes detected without updating "
                        "NoteWhileFixing.md. Verify GEMINI.md Post-Task Checklist: "
                        "(1) Document any bug, workaround, driver/hardware quirk, or tooling limitation "
                        "in NoteWhileFixing.md if applicable; "
                        "(2) Ask user confirmation if any convention/rule changed. "
                        "If neither applies, state that briefly and conclude."
                    ),
                }
            )
        )
        return 0

    print("{}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
