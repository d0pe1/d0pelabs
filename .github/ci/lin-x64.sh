#!/usr/bin/env bash
# CI: builds and tests the Linux plugin inside the build image, from the repository root.
# .github/workflows/ci.yml holds the pins and runs it the same way as locally:
#   docker run --rm -v "$PWD:$PWD" -w "$PWD" -e APT_SNAPSHOT -e RACK_SDK_URL -e RACK_SDK_SHA256 <image> bash .github/ci/lin-x64.sh
# Leaves dist/d0pelabs-<version>-lin-x64.vcvplugin and dist/SHA256SUMS: the package's sha256 (new on every run, tar keeps
# the checkout's times) and that of the plugin.so inside it (the same for the same commit and pins).
set -euo pipefail
: "${APT_SNAPSHOT:?}" "${RACK_SDK_URL:?}" "${RACK_SDK_SHA256:?}"

# The toolchain from the Ubuntu archive as it was at APT_SNAPSHOT (apt checks each package against the signed index),
# and the libraries libRack.so loads (MINOTAUR's state and preset tests link it for jansson).
echo "APT::Snapshot \"$APT_SNAPSHOT\";" > /etc/apt/apt.conf.d/50snapshot
apt-get update -qq
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends g++ make jq zstd unzip \
  libgl1 libx11-6 libasound2t64 libjack-jackd2-0 libpulse0 >/dev/null
g++ --version | head -n 1

# The Rack SDK, only at its pinned hash, at a fixed path: the asserts of its headers put that path into plugin.so.
curl -fsSL -o /tmp/rack-sdk.zip "$RACK_SDK_URL"
echo "$RACK_SDK_SHA256  /tmp/rack-sdk.zip" | sha256sum -c -
unzip -q /tmp/rack-sdk.zip -d /opt
export RACK_DIR=/opt/Rack-SDK

make -j"$(nproc)" dist
make test
cd dist
sha256sum -- *.vcvplugin */plugin.so | tee SHA256SUMS
