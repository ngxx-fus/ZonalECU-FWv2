<#
.SYNOPSIS
    Export Git author and committer identity into the CURRENT PowerShell session.

.DESCRIPTION
    Sets GIT_AUTHOR_NAME, GIT_AUTHOR_EMAIL, GIT_COMMITTER_NAME, and GIT_COMMITTER_EMAIL
    in the current PowerShell process so commands like `git pull`, `git merge`, `git rebase`,
    and `git commit` work without modifying global/local .gitconfig.

    IMPORTANT: You MUST dot-source this script (`. ` before the path) so variables persist
    in your current shell session.

.PARAMETER Unset
    Clear the temporary Git identity environment variables from the current session (also accepts --unset).

.EXAMPLE
    . .\FW-Common\scripts\github\duongnguyen\setup_github.ps1

.EXAMPLE
    . .\FW-Common\scripts\github\duongnguyen\setup_github.ps1 --unset
#>

param(
    [switch]$Unset,

    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ExtraArgs
)

$GH_USER_NAME  = "duongn776"
$GH_USER_EMAIL = "duongn776@gmail.com"

foreach ($arg in $ExtraArgs) {
    if ($arg -and ($arg.ToLowerInvariant() -eq "--unset")) {
        $Unset = $true
    }
}

if ($Unset) {
    Remove-Item Env:GIT_AUTHOR_NAME, Env:GIT_AUTHOR_EMAIL, Env:GIT_COMMITTER_NAME, Env:GIT_COMMITTER_EMAIL -ErrorAction SilentlyContinue
    Write-Host "Git identity cleared from current shell."
} else {
    $env:GIT_AUTHOR_NAME     = $GH_USER_NAME
    $env:GIT_AUTHOR_EMAIL    = $GH_USER_EMAIL
    $env:GIT_COMMITTER_NAME  = $GH_USER_NAME
    $env:GIT_COMMITTER_EMAIL = $GH_USER_EMAIL
    Write-Host "Git identity set for current shell: $env:GIT_AUTHOR_NAME <$env:GIT_AUTHOR_EMAIL>"
}
