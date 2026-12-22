#!/usr/bin/env bash
# Package a clean commit after build-wsl.sh has staged both executables.
set -euo pipefail
trap 'echo "Release check failed at line $LINENO." >&2' ERR
export LC_ALL=C
cd -- "$(dirname -- "$0")/.."
tag=$(sh tools/version.sh)
if [[ $tag != "${1:-}" ]]; then
    echo "The requested release tag does not match VERSION." >&2
    exit 1
fi
git diff --exit-code HEAD -- >/dev/null || {
    echo "Commit tracked changes before packaging the source archive." >&2
    exit 1
}

app=build/tfcard/apps/disctransfer
for program in disctransfer disc-sftp; do
    file="$app/$program"
    # ELF32 little-endian, EM_MIPS. Reject stale or host executables.
    [[ -x $file ]]
    [[ $(od -An -tx1 -N6 "$file" | tr -d ' \n') == 7f454c460101 ]]
    [[ $(od -An -tx1 -j18 -N2 "$file" | tr -d ' \n') == 0800 ]]
    expected=$tag
    if [[ $program == disctransfer ]]; then
        expected="DiscTransfer $tag"
        tr '\000' '\n' < "$file" | grep -aFx '/lib/ld-linux-mipsn8.so.1' >/dev/null
    fi
    tr '\000' '\n' < "$file" | grep -aFx "$expected" >/dev/null
done
grep -Fxq "DiscTransfer $tag" "$app/NOTICE.txt"
for script in build-wsl.sh wifi.sh tools/*.sh tests/*.sh "$app/wifi.sh"; do
    if LC_ALL=C grep -q $'\r' "$script"; then
        echo "$script must use LF." >&2
        exit 1
    fi
done

base="DiscTransfer-$tag"
out="$PWD/build/release"
mkdir -p "$out"
tf="$base-TF.zip"
source="$base-Source.zip"
# Info-ZIP updates existing archives in place. Always start with an empty one.
rm -f "$out/$tf"
(
    cd build/tfcard
    files=(apps/disctransfer/{app.json,icon.png,wifi.sh,NOTICE.txt,disctransfer,disc-sftp,licenses/*.txt})
    for file in "${files[@]}"; do
        [[ -f $file && ! -L $file ]]
    done
    zip -q -X "$out/$tf" "${files[@]}"
)
git archive --format=zip --prefix=DiscTransfer/ --output="$out/$source" HEAD
(
    cd "$out"
    unzip -tq "$tf"
    unzip -tq "$source"
    sha256sum "$tf" "$source" > "$base-SHA256SUMS.txt"
    sha256sum --check "$base-SHA256SUMS.txt"
)
