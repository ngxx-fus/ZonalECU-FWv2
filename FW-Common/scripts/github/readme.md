# GitHub & Multi-User Git Workflow Scripts

This directory contains per-developer Git helper scripts so multiple engineers sharing the same lab machine can commit, pull, merge, and push under their own GitHub identity without overwriting each other's configuration.

---

## 1. Directory Structure

```text
FW-Common/scripts/github/
├── readme.md                  # This guide
├── phunguyen/
│   ├── commit.ps1             # PowerShell commit/amend/push helper (ngxx-fus)
│   ├── commit.sh              # POSIX sh commit/amend/push helper (ngxx-fus)
│   ├── setup_github.ps1       # PowerShell session identity loader (ngxx-fus)
│   └── setup_github.sh        # POSIX sh session identity loader (ngxx-fus)
└── duongnguyen/
    ├── commit.ps1             # PowerShell commit/amend/push helper (duongn776)
    ├── commit.sh              # POSIX sh commit/amend/push helper (duongn776)
    ├── setup_github.ps1       # PowerShell session identity loader (duongn776)
    └── setup_github.sh        # POSIX sh session identity loader (duongn776)
```

---

## 2. One-Time Shared Machine Setup

To prevent accidentally committing under another developer's name/email on a shared Windows/Linux account, unset global identity and enable `useConfigOnly`:

```powershell
git config --global --unset-all user.name
git config --global --unset-all user.email
git config --global user.useConfigOnly true
```

---

## 3. Usage Guide

Replace `<user>` with `phunguyen` or `duongnguyen`.

### A. Quick Commit (`commit.ps1` / `commit.sh`)

Temporarily sets `GIT_AUTHOR_*` / `GIT_COMMITTER_*` for a single commit, formats the message as `ZE | MM/dd/yy HH:mm:ss | <Module> | <Summary>`, and cleans up environment variables afterward.

**PowerShell:**
```powershell
# Standard commit (with explicit Module | Summary)
.\FW-Common\scripts\github\<user>\commit.ps1 "W5500 | Update socket API"

# Separate Summary and Module, then push automatically
.\FW-Common\scripts\github\<user>\commit.ps1 "Update socket API" "W5500" --push

# Amend previous commit (keeps existing message) and push
.\FW-Common\scripts\github\<user>\commit.ps1 --amend --push

# Flags can appear before, between, or after the message
.\FW-Common\scripts\github\<user>\commit.ps1 --amend --push "W5500 | Fix message"
```

**POSIX Shell (`sh` / `bash` / Git Bash):**
```sh
./FW-Common/scripts/github/<user>/commit.sh "W5500 | Update socket API" --push
./FW-Common/scripts/github/<user>/commit.sh --amend --push
```

### B. Session Identity Setup (`setup_github.ps1` / `setup_github.sh`)

Use this when running `git pull`, `git merge`, `git rebase`, or manual `git commit` commands in the current terminal session. **You must dot-source (`. `) the script** so variables apply to your current shell.

**PowerShell:**
```powershell
# Load identity into current shell
. .\FW-Common\scripts\github\<user>\setup_github.ps1

# Clear identity when finished
. .\FW-Common\scripts\github\<user>\setup_github.ps1 --unset
```

**POSIX Shell:**
```sh
# Load identity into current shell
. ./FW-Common/scripts/github/<user>/setup_github.sh

# Clear identity when finished
. ./FW-Common/scripts/github/<user>/setup_github.sh --unset
```

---

## 4. SSH Key Setup (Recommended for `git push`)

1. Generate an SSH key (label `-C` does not need to be an email):
   ```powershell
   ssh-keygen -t ed25519 -C "remoted_lab" -f "$env:USERPROFILE\.ssh\remoted_lab"
   Get-Content "$env:USERPROFILE\.ssh\remoted_lab.pub" | Set-Clipboard
   ```
2. Add the copied `.pub` key in **GitHub $\rightarrow$ Settings $\rightarrow$ SSH and GPG keys $\rightarrow$ New SSH key**.
3. Configure `~/.ssh/config`:
   ```text
   Host github.com
       HostName github.com
       User git
       IdentityFile ~/.ssh/remoted_lab
       IdentitiesOnly yes
   ```
4. Ensure the repo remote uses SSH and verify:
   ```powershell
   git remote set-url origin git@github.com:ngxx-fus/ZonalECU-FWv2.git
   ssh -T git@github.com
   ```
