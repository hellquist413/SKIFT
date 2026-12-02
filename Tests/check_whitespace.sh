#!/bin/sh
# Checks every text file in the repository against the whitespace rules in .editorconfig:
# no tabs, no trailing spaces, LF line endings and a newline at the end of the file.
# Usage: Tests/check_whitespace.sh (CI runs it on every pull request that changes code)
# It reads the files as staged for the next commit (git add them first), which is also what a
# Windows checkout with core.autocrlf stores, so its CRLF working copies pass.
# The layout of the code itself is not checked; see docs/DECISIONS.md.
set -eu

cd "$(dirname "$0")/.."

TAB="$(printf '\t')"
CR="$(printf '\r')"
failed=0

# report <rule> <git grep arguments...>: lists the lines that break a rule
report()
{
    rule="$1"
    shift
    set +e
    found="$(git grep --cached -I -n "$@")"
    status=$?
    set -e
    [ "$status" -le 1 ] || { echo "git grep failed ($status)" >&2; exit 2; }
    [ -n "$found" ] || return 0
    echo "$rule: $(printf '%s\n' "$found" | wc -l | tr -d ' ') lines"
    printf '%s\n' "$found" | head -n 20 | sed 's/^/  /'
    failed=1
}

report "Tab (indent with spaces)" -F -e "$TAB"
report "Windows line ending (CRLF)" -F -e "$CR"
report "Trailing space" -E -e "[ $TAB]+$CR?\$"

# A file without a newline at the end: its last byte is not \n
missing="$(git grep --cached -I -l -e '' | while IFS= read -r file; do
    [ -z "$(git cat-file blob ":$file" | tail -c 1)" ] || printf '%s\n' "$file"
done)"
if [ -n "$missing" ]; then
    echo "No newline at the end of the file:"
    printf '%s\n' "$missing" | sed 's/^/  /'
    failed=1
fi

[ "$failed" -eq 0 ] && echo "Whitespace OK" || exit 1
