#!/usr/bin/env bash
# CI: builds and tests the Linux plugin inside the build image, from the repository root.
# .github/workflows/ci.yml holds the pins and runs it the same way as locally:
#   docker run --rm -v "$PWD:$PWD" -w "$PWD" -e APT_SNAPSHOT -e RACK_SDK_URL -e RACK_SDK_SHA256 <image> bash .github/ci/lin-x64.sh
# Leaves dist/d0pelabs-<version>-lin-x64.vcvplugin and dist/SHA256SUMS.
set -euo pipefail
: "${APT_SNAPSHOT:?}" "${RACK_SDK_URL:?}" "${RACK_SDK_SHA256:?}"

# The toolchain from the Ubuntu archive as it was at APT_SNAPSHOT (apt checks each package against the signed index),
# and the libraries libRack.so loads (MINOTAUR's state and preset tests link it for jansson).
echo "APT::Snapshot \"$APT_SNAPSHOT\";" > /etc/apt/apt.conf.d/50snapshot
apt-get update -qq
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends g++ make jq zstd unzip \
  libgl1 libx11-6 libasound2t64 libjack-jackd2-0 libpulse0 >/dev/null
g++ --version | head -n 1

# The Rack SDK, only at its pinned hash.
sdk=$(mktemp -d)
curl -fsSL -o "$sdk/sdk.zip" "$RACK_SDK_URL"
echo "$RACK_SDK_SHA256  $sdk/sdk.zip" | sha256sum -c -
unzip -q "$sdk/sdk.zip" -d "$sdk"
export RACK_DIR="$sdk/Rack-SDK"

make -j"$(nproc)" dist
make test
cd dist
sha256sum -- *.vcvplugin | tee SHA256SUMS
