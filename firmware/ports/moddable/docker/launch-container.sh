#!/bin/bash
WORKDIR=/workspace
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)" || exit
REPO_ROOT="$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel)" || exit
xhost +local:
docker run \
    --rm -it \
    --privileged \
    --group-add dialout \
    --user "$(id -u):$(id -g)" \
    --mount "type=bind,src=${REPO_ROOT},dst=${WORKDIR}" \
    --workdir "${WORKDIR}/firmware/ports/moddable" \
    -e DISPLAY=$DISPLAY \
    --net=host \
    stack-chan/dev \
    bash
xhost -local:
