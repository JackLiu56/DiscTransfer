#!/usr/bin/env bash
# Run inside a Linux filesystem (WSL Ubuntu x86_64). Local build cache only.
set -euo pipefail
cd -- "$(dirname -- "$0")"
if [[ $PWD == *" "* ]]; then
    echo "Copy the project into a Linux directory without spaces first." >&2
    exit 1
fi
repo=${SDK_REPO:-/mnt/e/Documents/snowsky_disc_third_party_application}
commit=${SDK_COMMIT:-aebf97fe15fa25cf7fab8b80f7188d6e4fe21792}
if [[ ! $commit =~ ^[0-9a-f]{40}$ ]]; then
    echo "SDK_COMMIT must be a full Git commit ID." >&2
    exit 1
fi
cache="$PWD/build/tools"
sdk="$cache/sdk-$commit"
mkdir -p "$cache"
if [[ ! -f "$sdk/.exported" ]]; then
    mkdir -p "$sdk"
    git -c safe.directory="$repo" -c core.autocrlf=false -C "$repo" archive "$commit" -- \
        include lib toolchain third_party/lv_drivers third_party/lvgl/include \
        third_party/lvgl/lib third_party/freetype/include third_party/freetype/lib |
        tar -xf - -C "$sdk"
    touch "$sdk/.exported"
fi

fetch() {
    local url=$1 filename=$2 checksum=$3
    if [[ ! -f "$filename" ]]; then
        curl -fLSs --retry 2 "$url" -o "$filename.part"
        echo "$checksum  $filename.part" | sha256sum -c -
        mv "$filename.part" "$filename"
    else
        echo "$checksum  $filename" | sha256sum -c -
    fi
}

# Some Windows SDK checkouts lack a host dependency of GCC 8 cc1.
cc1="$sdk/toolchain/usr/lib/gcc-cross/mipsel-linux-gnu/8/cc1"
if ldd "$cc1" | grep 'libisl.so.19 => not found' >/dev/null; then
    fetch "https://archive.debian.org/debian/pool/main/i/isl/libisl19_0.20-2_amd64.deb" \
        "$cache/libisl19.deb" d51e27d3fcba9bd0fe5f3303b61d08ebbd1a3bc57c40d467338b34f5d4ee762f
    dpkg-deb -x "$cache/libisl19.deb" "$cache/host"
    export LD_LIBRARY_PATH="$cache/host/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
if ldd "$cc1" | grep 'not found'; then
    echo "Install the host prerequisites listed in README.md." >&2
    exit 1
fi

if [[ ! -x "$cache/go/bin/go" ]]; then
    fetch "https://dl.google.com/go/go1.27.5.linux-amd64.tar.gz" \
        "$cache/go.tar.gz" 174b28eaedab04ef98bf14ee72d24122d14f66fcde618c76028b61d9f88fff91
    tar -xzf "$cache/go.tar.gz" -C "$cache"
fi
export PATH="$cache/go/bin:$PATH" GOTOOLCHAIN=local GOCACHE="$cache/gocache"
export GOENV=off GOFLAGS=-buildvcs=false GOPATH="$cache/gopath" GOTELEMETRY=off
make SDK_ROOT="$sdk" test
make -j2 SDK_ROOT="$sdk" package
"$sdk/toolchain/bin/mips-linux-gnu-readelf" -l build/disctransfer | grep 'program interpreter'
echo "Copy build/tfcard/apps/disctransfer to the card's apps directory."

