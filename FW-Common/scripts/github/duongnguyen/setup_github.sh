#!/bin/sh
#
# Export Git author and committer identity into the CURRENT shell session.
# Useful when running `git pull`, `git merge`, `git rebase`, or `git commit`
# on a shared machine without modifying global/local .gitconfig.
#
# IMPORTANT: You MUST source this script using `.` or `source`:
#   . ./FW-Common/scripts/github/duongnguyen/setup_github.sh
#
# To clear the variables from the current shell:
#   . ./FW-Common/scripts/github/duongnguyen/setup_github.sh --unset
#

GH_USER_NAME="duongn776"
GH_USER_EMAIL="duongn776@gmail.com"

if [ "${1:-}" = "--unset" ]; then
    unset GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL
    echo "Git identity cleared from current shell."
else
    export GIT_AUTHOR_NAME="$GH_USER_NAME"
    export GIT_AUTHOR_EMAIL="$GH_USER_EMAIL"
    export GIT_COMMITTER_NAME="$GH_USER_NAME"
    export GIT_COMMITTER_EMAIL="$GH_USER_EMAIL"
    echo "Git identity set for current shell: $GIT_AUTHOR_NAME <$GIT_AUTHOR_EMAIL>"
fi
