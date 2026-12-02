<#
.SYNOPSIS
    Commit staged Git changes using a dedicated author/committer identity and project commit format.

.DESCRIPTION
    Clears any inherited Git author/committer environment variables, temporarily sets the
    configured user identity for this commit only, formats the commit message as
    "ZE | MM/dd/yy HH:mm:ss | <Module> | <Summary>", and cleans up the environment variables
    afterward so other users sharing the same machine are not affected.

.PARAMETER Message
    Commit summary (or "<Module> | <Summary>"). If omitted, the script prompts interactively.

.PARAMETER Module
    Subsystem/module label used when Message does not already contain "|". Defaults to "General".

.EXAMPLE
    .\FW-Common\scripts\github\duongnguyen\commit.ps1 "W5500 | Update socket API"

.EXAMPLE
    .\FW-Common\scripts\github\duongnguyen\commit.ps1 "Update socket API" "W5500"

.EXAMPLE
    .\FW-Common\scripts\github\duongnguyen\commit.ps1
#>

param(
    [Parameter(Position = 0, Mandatory = $false)]
    [string]$Message,

    [Parameter(Position = 1, Mandatory = $false)]
    [string]$Module = "General"
)

$GH_USER_NAME  = "duongn776"
$GH_USER_EMAIL = "duongn776@gmail.com"
$COMMIT_PREX   = "ZE | $(Get-Date -Format 'MM/dd/yy HH:mm:ss')"

# Prompt interactively if no commit message was passed
if ([string]::IsNullOrWhiteSpace($Message)) {
    $Message = Read-Host "Enter commit message"
    if ([string]::IsNullOrWhiteSpace($Message)) {
        Write-Error "Commit message cannot be empty."
        exit 1
    }
}

# Preserve "<Module> | <Summary>" if already provided by caller
$fullMessage = if ($Message -match '\|') {
    "$COMMIT_PREX | $Message"
} else {
    "$COMMIT_PREX | $Module | $Message"
}

try {
    # 1. Clear any inherited Git author/committer environment variables
    Remove-Item Env:GIT_AUTHOR_NAME, Env:GIT_AUTHOR_EMAIL, Env:GIT_COMMITTER_NAME, Env:GIT_COMMITTER_EMAIL -ErrorAction SilentlyContinue

    # 2. Apply per-user identity for this commit only
    $env:GIT_AUTHOR_NAME     = $GH_USER_NAME
    $env:GIT_AUTHOR_EMAIL    = $GH_USER_EMAIL
    $env:GIT_COMMITTER_NAME  = $GH_USER_NAME
    $env:GIT_COMMITTER_EMAIL = $GH_USER_EMAIL

    # 3. Execute commit with standardized prefix
    git commit -m $fullMessage
}
finally {
    # Always clean up temporary identity variables
    Remove-Item Env:GIT_AUTHOR_NAME, Env:GIT_AUTHOR_EMAIL, Env:GIT_COMMITTER_NAME, Env:GIT_COMMITTER_EMAIL -ErrorAction SilentlyContinue
}
