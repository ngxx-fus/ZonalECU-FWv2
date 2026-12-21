<#
.SYNOPSIS
    Commit staged Git changes using a dedicated author/committer identity and project commit format.

.DESCRIPTION
    Clears any inherited Git author/committer environment variables, temporarily sets the
    configured user identity for this commit only, formats the commit message as
    "ZE | MM/dd/yy HH:mm:ss | <Module> | <Summary>", optionally amends the previous commit
    (-Amend / --amend) and/or pushes (-Push / --push), and cleans up the environment
    variables afterward so other users sharing the same machine are not affected.

.PARAMETER Message
    Commit summary (or "<Module> | <Summary>"). If omitted without -Amend, prompts interactively.
    If omitted with -Amend, keeps the existing commit message (--no-edit).

.PARAMETER Module
    Subsystem/module label used when Message does not already contain "|". Defaults to "General".

.PARAMETER Amend
    Amend the previous commit (also accepts --amend).

.PARAMETER Push
    Push to the remote after a successful commit (also accepts --push; uses --force-with-lease with Amend).

.EXAMPLE
    .\FW-Common\scripts\github\duongnguyen\commit.ps1 "W5500 | Update socket API"

.EXAMPLE
    .\FW-Common\scripts\github\duongnguyen\commit.ps1 "Update socket API" "W5500" --push

.EXAMPLE
    .\FW-Common\scripts\github\duongnguyen\commit.ps1 --amend --push
#>

param(
    [Parameter(Position = 0, Mandatory = $false)]
    [string]$Message,

    [Parameter(Position = 1, Mandatory = $false)]
    [string]$Module = "General",

    [switch]$Amend,

    [switch]$Push,

    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ExtraArgs
)

$GH_USER_NAME  = "duongn776"
$GH_USER_EMAIL = "duongn776@gmail.com"
$COMMIT_PREX   = "ZE | $(Get-Date -Format 'MM/dd/yy HH:mm:ss')"

# Parse GNU-style flags (--amend, --push) whether passed in ExtraArgs or positional slots
$filteredPositional = @()
foreach ($arg in @($Message, $Module) + $ExtraArgs) {
    if ([string]::IsNullOrWhiteSpace($arg)) { continue }
    switch ($arg.ToLowerInvariant()) {
        "--amend" { $Amend = $true }
        "--push"  { $Push  = $true }
        default   { $filteredPositional += $arg }
    }
}

$Message = if ($filteredPositional.Count -ge 1) { $filteredPositional[0] } else { "" }
$Module  = if ($filteredPositional.Count -ge 2) { $filteredPositional[1] } else { "General" }

# Prompt interactively only when creating a new commit without a message
if (-not $Amend -and [string]::IsNullOrWhiteSpace($Message)) {
    $Message = Read-Host "Enter commit message"
    if ([string]::IsNullOrWhiteSpace($Message)) {
        Write-Error "Commit message cannot be empty."
        exit 1
    }
}

$fullMessage = ""
if (-not [string]::IsNullOrWhiteSpace($Message)) {
    $fullMessage = if ($Message -match '\|') {
        "$COMMIT_PREX | $Message"
    } else {
        "$COMMIT_PREX | $Module | $Message"
    }
}

try {
    # 1. Clear any inherited Git author/committer environment variables
    Remove-Item Env:GIT_AUTHOR_NAME, Env:GIT_AUTHOR_EMAIL, Env:GIT_COMMITTER_NAME, Env:GIT_COMMITTER_EMAIL -ErrorAction SilentlyContinue

    # 2. Apply per-user identity for this commit only
    $env:GIT_AUTHOR_NAME     = $GH_USER_NAME
    $env:GIT_AUTHOR_EMAIL    = $GH_USER_EMAIL
    $env:GIT_COMMITTER_NAME  = $GH_USER_NAME
    $env:GIT_COMMITTER_EMAIL = $GH_USER_EMAIL

    # 3. Build git commit arguments and execute
    $commitArgs = @("commit")
    if ($Amend) {
        $commitArgs += "--amend"
        if ([string]::IsNullOrWhiteSpace($fullMessage)) {
            $commitArgs += "--no-edit"
        } else {
            $commitArgs += @("-m", $fullMessage)
        }
    } else {
        $commitArgs += @("-m", $fullMessage)
    }

    & git @commitArgs
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }

    # 4. Push if requested
    if ($Push) {
        if ($Amend) {
            & git push --force-with-lease
        } else {
            & git push
        }
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
}
finally {
    # Always clean up temporary identity variables
    Remove-Item Env:GIT_AUTHOR_NAME, Env:GIT_AUTHOR_EMAIL, Env:GIT_COMMITTER_NAME, Env:GIT_COMMITTER_EMAIL -ErrorAction SilentlyContinue
}
