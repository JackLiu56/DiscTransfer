#!/bin/sh
# Test the release gate against a disposable Git history.
set -eu
script="$PWD/tools/version.sh"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
git init -q
git config user.name "Release tests"
git config user.email "release-tests@example.invalid"
git config commit.gpgsign false
git config core.autocrlf false

commit() {
    git add -A
    git commit -q --allow-empty -m "Release fixture"
}

expect() {
    result=$(sh "$script" --changed "$1")
    if [ "$result" != "$2" ]; then
        echo "Expected '$2', got '$result'." >&2
        exit 1
    fi
}

commit
empty=$(git rev-parse HEAD)
echo 0.2.0 > VERSION
commit
base=$(git rev-parse HEAD)
expect 0000000000000000000000000000000000000000 ""
expect "$empty" ""
echo docs > README
commit
expect "$base" ""
printf ' 0.2.0 \r\n\n' > VERSION
expect "$base" ""

echo 0.2.1 > VERSION
commit
echo more >> README
commit
expect "$base" V0.2.1
echo 0.2.0 > VERSION
commit
expect "$base" ""
echo 0.2.1 > VERSION
git tag V0.2.1
expect "$base" ""
echo 0.10.0 > VERSION
expect "$base" V0.10.0

for value in '' '0.02.1' '1.2' '1.2.3.4' 'v1.2.3' '1.2.3 extra' '1.2.3\n1.2.4' '1.2.3\nbad=output'; do
    printf '%b\n' "$value" > VERSION
    if sh "$script" --changed "$base" >/dev/null 2>&1; then
        echo "Accepted invalid version '$value'." >&2
        exit 1
    fi
done
rm VERSION
expect "$base" ""
echo "PASS: initial import, unchanged, multi-commit, revert, tags, invalid and deleted VERSION"
