#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

IMAGE_NAME="entrynav2-xdrive-tc:latest"

echo "=== Building Docker Cross-Compiler Image (${IMAGE_NAME}) ==="
docker build -t "${IMAGE_NAME}" -f "${SCRIPT_DIR}/Dockerfile" "${SCRIPT_DIR}"

echo "=== Compiling armhf binaries inside container ==="
docker run --rm -v "${ROOT_DIR}:/workspace" "${IMAGE_NAME}" bash -c "make arm && python3 tools/package_release.py"

echo "=== Build finished! Artifacts are located in ${ROOT_DIR}/dist ==="
