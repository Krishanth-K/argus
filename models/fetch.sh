#!/bin/sh
# Download the face models into models/ and verify their checksums.
# Usage: models/fetch.sh
set -eu
cd "$(dirname "$0")"
base=https://github.com/opencv/opencv_zoo/raw/main/models

fetch() {  # fetch <zoo folder> <file>
    if [ ! -f "$2" ]; then
        echo "downloading $2"
        part=$(mktemp "$2.XXXXXXXX")
        trap 'rm -f -- "$part"' EXIT
        curl --proto '=https' --proto-redir '=https' -fL --retry 3 -o "$part" "$base/$1/$2"
        checksum=$(awk -v file="$2" '$2 == file { print $1 }' checksums.sha256)
        printf '%s  %s\n' "$checksum" "$part" | sha256sum -c -
        chmod 0644 "$part"
        mv -T -- "$part" "$2"
        trap - EXIT
    fi
}

fetch face_detection_yunet   face_detection_yunet_2023mar.onnx    # MIT
fetch face_recognition_sface face_recognition_sface_2021dec.onnx  # Apache-2.0
sha256sum -c checksums.sha256
