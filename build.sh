#!/usr/bin/env bash
# Build out/volbridge.elf and out/vol_shellui.elf with Docker.
# The first run builds a local builder image from ./Dockerfile (needs network).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMAGE="${PS5VOL_BUILDER_IMAGE:-ps5vol-builder}"

if ! docker image inspect "${IMAGE}" >/dev/null 2>&1; then
  echo "[build] building ${IMAGE} from Dockerfile (first run only)"
  docker build -t "${IMAGE}" "${ROOT}"
fi

rm -rf "${ROOT}/out"
docker run --rm \
  --user "$(id -u):$(id -g)" \
  -e HOME=/tmp \
  -v "${ROOT}:/src" \
  -w /src \
  "${IMAGE}" \
  bash -lc '
    set -euo pipefail
    export PATH="$PS5_PAYLOAD_SDK/bin:$PATH"
    rm -rf /tmp/volbuild
    prospero-cmake -S /src/upstream/source -B /tmp/volbuild -G Ninja \
      -DCMAKE_BUILD_TYPE=Release -DPS5_PAYLOAD_SDK="$PS5_PAYLOAD_SDK"
    cmake --build /tmp/volbuild --target volbridge -j"$(nproc)"
    mkdir -p /src/out /src/native/assets/payload
    cp /tmp/volbuild/bin/volbridge.elf /src/out/volbridge.elf
    cp /tmp/volbuild/bin/vol_shellui.elf /src/out/vol_shellui.elf
    cp /src/out/volbridge.elf /src/native/assets/payload/volbridge.elf
    export USE_CCACHE=0
    (cd /src/native && bash tools/build.sh Folder)
    cp /src/native/dist/PPSA91085.zip /src/out/PPSA91085.zip
  '

ls -l "${ROOT}/out/volbridge.elf" "${ROOT}/out/vol_shellui.elf" \
  "${ROOT}/out/PPSA91085.zip"
