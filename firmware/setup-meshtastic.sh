#!/usr/bin/env bash
# Clone the pinned Meshtastic firmware release into firmware/meshtastic/, apply
# the meshthingy patches and link the board files (firmware/meshtastic-variant/).
# Safe to re-run. Build afterwards with:  cd firmware/meshtastic && pio run -e meshthingy
set -euo pipefail

TAG="v2.7.26.54e0d8d"

here="$(cd "$(dirname "$0")" && pwd)"
dest="$here/meshtastic"
variant="$here/meshtastic-variant"

if [ ! -d "$dest/.git" ]; then
  echo "Cloning Meshtastic $TAG..."
  git clone --depth 1 --branch "$TAG" --recurse-submodules --shallow-submodules \
    https://github.com/meshtastic/firmware.git "$dest"
fi

for patch in "$variant"/patches/*.patch; do
  [ -e "$patch" ] || continue
  if git -C "$dest" apply --reverse --check "$patch" 2>/dev/null; then
    echo "Already applied: $(basename "$patch")"
  else
    echo "Applying: $(basename "$patch")"
    git -C "$dest" apply "$patch"
  fi
done

ln -sfn "$variant/variants/esp32s3/meshthingy" "$dest/variants/esp32s3/meshthingy"
ln -sfn "$variant/boards/meshthingy.json" "$dest/boards/meshthingy.json"
echo "Ready: cd $dest && pio run -e meshthingy"
