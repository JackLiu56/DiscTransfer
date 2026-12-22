#!/bin/sh
# The Makefile and release workflow share the same version parser.
set -eu
parse_version() {
    LC_ALL=C awk '
        { sub(/\r$/, "") }
        NF {
            ++count
            if (NF != 1 || count != 1) exit 1
            n = split($1, parts, /[.]/)
            if (n != 3) exit 1
            for (i = 1; i <= n; ++i)
                if (parts[i] !~ /^(0|[1-9][0-9]*)$/) exit 1
            tag = "V" $1
        }
        END {
            if (count != 1 || !tag) exit 1
            print tag
        }
    '
}

if [ "$#" -eq 0 ]; then
    parse_version < VERSION
    exit
fi

# Compare the endpoints of the entire push, including multi-commit merges.
[ "$#" -eq 2 ] && [ "$1" = "--changed" ] || exit 2
before=$2
[ -f VERSION ] || exit 0
tag=$(parse_version < VERSION) || {
    echo "Invalid VERSION. Expected X.Y.Z, for example 0.2.1." >&2
    exit 1
}
[ "$before" != 0000000000000000000000000000000000000000 ] || exit 0
git cat-file -e "$before^{commit}"
# The first check-in establishes the baseline without publishing a release.
git cat-file -e "$before:VERSION" 2>/dev/null || exit 0
old=$(git show "$before:VERSION")
previous=$(printf '%s\n' "$old" | parse_version) || previous=
[ "$tag" != "$previous" ] || exit 0
if git show-ref --verify --quiet "refs/tags/$tag"; then
    echo "Skipping existing tag $tag." >&2
    exit 0
fi
printf '%s\n' "$tag"
