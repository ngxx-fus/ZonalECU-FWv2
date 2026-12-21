# ZonalECU-FWv2 Master Guidelines & Architecture

This document persists repository-level rules, multi-target architecture definitions, and workflow guidelines for AI coding assistants and developers.

> [!IMPORTANT]
> - Detailed ESP32 rules and coding standards are maintained in [FW-ESP/GEMINI.md](FW-ESP/GEMINI.md) and [FW-ESP/CodingRules.md](FW-ESP/CodingRules.md).
> - Detailed STM32 rules and coding standards are maintained in [FW-STM/GEMINI.md](FW-STM/GEMINI.md) and [FW-STM/RULES.md](FW-STM/RULES.md).

---

## 1. Interaction & Workflow Rules
- **Rule Confirmation (Meta-Rule)**: After each user request, if any new rule, project convention, or architectural pattern is established or modified, the assistant must ask the user for confirmation before appending/updating it in `GEMINI.md` or `CodingRules.md`.
- **Mandatory Pre-Task Context & Lessons Review**: Before modifying or implementing any code, the assistant **MUST** read `GEMINI.md`, `CodingRules.md`, and [`NoteWhileFixing.md`](NoteWhileFixing.md) to thoroughly review past troubleshooting cases, architectural decisions, syntax pitfalls, and anti-patterns, ensuring no documented mistakes are repeated.
- **Structural Change Confirmation (Mandatory)**: Whenever any structural change is proposed — including file/directory reorganization, moving/renaming/merging files, code architecture modifications, or restructuring documentation — the assistant **MUST** explicitly explain the intended structural changes and ask for user confirmation BEFORE making any edits.
- **Directory README & Context Alignment (Pre-Modification Check)**: Whenever modifying code or configuration in any directory, the assistant **MUST** first read the local `readme.md`, project-level `readme.md`, `GEMINI.md`, and local rules. Verify whether the local directory's Readme aligns with the intended modification.
- **Brief Pre-Execution Explanation**: The assistant **MUST** provide a brief explanation of what it is about to do and why BEFORE performing any edits or tool executions.
- **Troubleshooting & Engineering Lessons Log (`NoteWhileFixing.md` — Mandatory)**: Whenever any bug, CI failure, tool conflict, technical limitation, **tooling/script workaround, hardware/driver quirk, or environment constraint** is diagnosed, worked around, or resolved (even during feature or script development), the assistant **MUST** document the symptom, root cause, fix/workaround applied, and preventive lesson in [`NoteWhileFixing.md`](NoteWhileFixing.md) at the repository root.
- **Post-Task Verification Checklist (Mandatory)**: Before sending the final response after any code, script, or config change, the assistant **MUST** explicitly verify:
  1. Did this task uncover or work around any technical limitation, driver/hardware behavior, or tooling/environment quirk? If yes $\rightarrow$ update [`NoteWhileFixing.md`](NoteWhileFixing.md) first.
  2. Did this task establish or modify any convention/rule? If yes $\rightarrow$ ask the user for confirmation before updating `GEMINI.md` or `CodingRules.md`.
- **Language Convention**: All source code comments, header file documentation, function descriptions, build scripts, and project documentation (`README` / markdown files) must be written strictly in **English**.

---

## 2. Multi-Target Ecosystem Overview

| Directory | Target Hardware | Purpose | Build System |
| :--- | :--- | :--- | :--- |
| [**FW-ESP/**](FW-ESP/readme.md) | ESP32-S3 (Xtensa Dual-Core LX7 240MHz) | Core Gateway, Ethernet W5500, SOME/IP Protocol, Lifecycle | ESP-IDF v6.1 (`xtensa-esp32s3-elf-gcc`) |
| [**FW-STM/**](FW-STM/readme.md) | STM32F103C8T6 (ARM Cortex-M3 72MHz) | Real-time Sub-ECU, Sensor Acquisition, Actuator Control, CAN Node | ARM GCC (`arm-none-eabi-gcc`) |
| [**FW-Common/**](FW-Common/readme.md) | Multi-target | Shared diagrams (`drawio/`), Cross-target docs & Doxygen (`doc/`) | Doxygen / Graphviz |

---

## 3. Toolchain & CI/CD Pipeline
- **Clangd Static Analysis**: `.clangd` is maintained at project root pointing to `FW-ESP/build/compile_commands.json` to enable full semantic AST analysis across all subsystems.
- **GitHub Actions (`.github/workflows/ci.yml`)**:
  - `Job 0`: Git Conventions check.
  - `Job 1`: Clangd static analysis across `FW-Common`, `FW-ESP`, and `FW-STM`.
  - `Job 2`: `FW-STM` build placeholder.
  - `Job 3`: `FW-ESP` build using ESP-IDF v6.1.
  - `Job 4`: Project Doxygen documentation (outputs to `FW-Common/doc/doxygen_html`).
  - `Job 5`: Deploy documentation to GitHub Pages.

---

## 4. Ponytail Mode (Always-On Engineering Discipline)
- **Active Skill**: On every coding, debugging, refactoring, or review request, the assistant **MUST** read and apply the installed [`ponytail` skill](~/.gemini/config/plugins/ponytail/skills/ponytail/SKILL.md) (default level: `full`, unless switched via `/ponytail [lite | full | ultra | off]`).
- **Core Principles**:
  - **Smallest complete change**: Solve the whole problem with the least new code; finish every caller, test, and config your change affects, without adding unrequested abstractions, wrappers, options, or boilerplate.
  - **Reuse first**: Prefer existing codebase helpers/patterns, standard library/platform features, or already-installed dependencies before writing new code.
  - **Checks & shortcuts**: New non-trivial logic (branches, loops, parsers, scripts, hardware/protocol logic) ships with at least one small test or self-check; any deliberate shortcut uses `shortcut: <the limit>, <when to upgrade>`.
  - **Never cut**: Trust-boundary validation, error handling that prevents data loss, security, hardware calibration, or anything explicitly requested by the user.
  - **Reply footer**: End coding/change replies with 1–2 concise lines stating what was skipped or not checked, and any risk the user should know.
