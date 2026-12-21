#!/bin/sh
#
# Commit staged Git changes using a dedicated author/committer identity and project commit format.
#
# Usage:
#   ./FW-Common/scripts/github/duongnguyen/commit.sh [OPTIONS] [Message] [Module]
#
# Options:
#   --amend   Amend the previous commit (uses --no-edit if Message is omitted)
#   --push    Push after a successful commit (uses --force-with-lease with --amend)
#   -h, --help  Show this help message
#
# Examples:
#   ./FW-Common/scripts/github/duongnguyen/commit.sh "W5500 | Update socket API"
#   ./FW-Common/scripts/github/duongnguyen/commit.sh "Update socket API" "W5500" --push
#   ./FW-Common/scripts/github/duongnguyen/commit.sh --amend --push
#

set -eu

GH_USER_NAME="duongn776"
GH_USER_EMAIL="duongn776@gmail.com"
COMMIT_PREX="ZE | $(date +"%m/%d/%y %H:%M:%S")"

AMEND=0
PUSH=0
MESSAGE=""
MODULE="General"
POS_COUNT=0

# Parse flags (--amend, --push) and positional arguments in any order
for arg in "$@"; do
    case "$arg" in
        --amend)
            AMEND=1
            ;;
        --push)
            PUSH=1
            ;;
        -h|--help)
            sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            if [ "$POS_COUNT" -eq 0 ]; then
                MESSAGE="$arg"
                POS_COUNT=1
            elif [ "$POS_COUNT" -eq 1 ]; then
                MODULE="$arg"
                POS_COUNT=2
            fi
            ;;
    esac
done

# Prompt interactively only when creating a new commit without a message
if [ "$AMEND" -eq 0 ] && [ -z "$MESSAGE" ]; then
    printf "Enter commit message: "
    IFS= read -r MESSAGE || true
    if [ -z "$MESSAGE" ]; then
        echo "Error: Commit message cannot be empty." >&2
        exit 1
    fi
fi

FULL_MESSAGE=""
if [ -n "$MESSAGE" ]; then
    case "$MESSAGE" in
        *"|"*)
            FULL_MESSAGE="$COMMIT_PREX | $MESSAGE"
            ;;
        *)
            FULL_MESSAGE="$COMMIT_PREX | $MODULE | $MESSAGE"
            ;;
    esac
fi

cleanup() {
    unset GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL
}
trap cleanup EXIT INT TERM

# 1. Clear any inherited Git author/committer environment variables
cleanup

# 2. Apply per-user identity for this commit only
export GIT_AUTHOR_NAME="$GH_USER_NAME"
export GIT_AUTHOR_EMAIL="$GH_USER_EMAIL"
export GIT_COMMITTER_NAME="$GH_USER_NAME"
export GIT_COMMITTER_EMAIL="$GH_USER_EMAIL"

# 3. Execute commit
if [ "$AMEND" -eq 1 ]; then
    if [ -z "$FULL_MESSAGE" ]; then
        git commit --amend --no-edit
    else
        git commit --amend -m "$FULL_MESSAGE"
    fi
else
    git commit -m "$FULL_MESSAGE"
fi

# 4. Push if requested
if [ "$PUSH" -eq 1 ]; then
    if [ "$AMEND" -eq 1 ]; then
        git push --force-with-lease
    else
        git push
    fi
fi
