#!/usr/bin/env bash
# Host builds of firmware code, no board needed (see README.md):
#   tools/hostsim/build.sh screens        render every scripted screen to out/*.pbm + out/sheet.png
#   tools/hostsim/build.sh gauge [n|c|s|g] [charger offset V] [cell R ohm] [mAh]  (0.225, 0.35, 1500)
#   tools/hostsim/build.sh mesh           Meshtastic wire format + router tests, AES checked with openssl
#   tools/hostsim/build.sh phone          the Meshtastic phone-app BLE protocol against the real router
# Needs g++/gcc and one `pio run` first (for .pio/libdeps/meshthingy/U8g2).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
fw="$(cd "$here/../.." && pwd)"
u8="$fw/.pio/libdeps/meshthingy/U8g2/src/clib"
out="$here/out"
pio="$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")"
mkdir -p "$out"

if [ ! -d "$u8" ]; then
  echo "No $u8: run 'pio run' in $fw once first" >&2
  exit 1
fi
if [ ! -f "$out/libu8g2.a" ]; then
  echo "Building the U8g2 C library (one-time)..."
  rm -rf "$out/u8g2" && mkdir -p "$out/u8g2"
  (cd "$out/u8g2" && gcc -O1 -w -c -I"$u8" "$u8"/*.c && ar rcs "$out/libu8g2.a" ./*.o)
  rm -rf "$out/u8g2"
fi

# rweather/Crypto: the AES that Meshtastic itself uses, for proto.cpp on the host.
crypto=""
for d in "$fw"/meshtastic/.pio/libdeps/*/Crypto "$out"/libs/Crypto; do
  if [ -f "$d/CTR.h" ]; then crypto="$d"; break; fi
done
if [ -z "$crypto" ]; then
  echo "Fetching rweather/Crypto for the host build (one-time)..."
  mkdir -p "$out/libs"
  "$pio" lib --storage-dir "$out/libs" install "rweather/Crypto@0.4.0" >/dev/null
  crypto="$out/libs/Crypto"
fi
crypto_src=("$crypto"/{AES128,AES256,AESCommon,BlockCipher,Cipher,CTR,Crypto}.cpp)

cxx=(g++ -std=gnu++17 -O0 -w -DHOST_BUILD -I"$here/stubs" -I"$u8" -I"$fw/include" -I"$crypto")

case "${1:-screens}" in
  screens)
    "${cxx[@]}" "$here/screens.cpp" \
      "$fw"/src/apps/{ui,clock,weather,gps,level,timer,battery,settings_menu,info,mesh_app,wifi_app,cat,birthday}.cpp \
      "$fw"/src/{icons,settings,clock,history,main,beacon_logic,orient,sound}.cpp "$fw"/src/mesh/proto.cpp "${crypto_src[@]}" \
      "$out/libu8g2.a" -o "$out/screens"
    rm -f "$out"/*.pbm
    (cd "$out" && ./screens .)
    names=$(cd "$out" && ls -tr ./*.pbm | sed 's|^\./||; s|\.pbm$||')
    wide=$(printf '%s\n' $names | grep -v '^tall_' || true)
    tall=$(printf '%s\n' $names | grep '^tall_' || true)
    # shellcheck disable=SC2086
    python3 -I "$here/sheet.py" "$out" "$out/sheet.png" $wide
    echo "Wrote $out/sheet.png (row col name above)"
    if [ -n "$tall" ]; then
      # shellcheck disable=SC2086
      python3 -I "$here/sheet.py" "$out" "$out/sheet_tall.png" $tall
      echo "Wrote $out/sheet_tall.png (portrait screens)"
    fi
    ;;
  gauge)
    "${cxx[@]}" "$here/gauge.cpp" "$fw"/src/{power,settings,icons}.cpp "$fw"/src/mesh/proto.cpp \
      "${crypto_src[@]}" "$out/libu8g2.a" -o "$out/gauge"
    "$out/gauge" "${2:-n}" "${@:3}"
    ;;
  mesh)
    "${cxx[@]}" "$here/meshtest.cpp" "$fw"/src/mesh/proto.cpp "${crypto_src[@]}" -o "$out/meshtest"
    "$out/meshtest" | tee "$out/meshtest.txt"
    # The same packet through openssl's AES-128-CTR, as mbedtls does it on the chip
    k=$(sed -n 's/^key *//p' "$out/meshtest.txt")
    iv=$(sed -n 's/^iv *//p' "$out/meshtest.txt")
    plain=$(sed -n 's/^plain *//p' "$out/meshtest.txt")
    want=$(sed -n 's/^cipher *//p' "$out/meshtest.txt")
    got=$(printf '%s' "$plain" | xxd -r -p | openssl enc -aes-128-ctr -K "$k" -iv "$iv" -nosalt | xxd -p | tr -d '\n')
    if [ "$got" = "$want" ]; then echo "ok    openssl AES-CTR gives the same ciphertext"; else echo "FAIL  openssl: $got"; exit 1; fi
    # The router as the handheld builds it, then as the station does (roles, traffic records)
    for station in 0 1; do
      "${cxx[@]}" -DSTATION=$station "$here/routertest.cpp" "$fw"/src/mesh/{mesh,proto,traffic}.cpp "$fw"/src/settings.cpp \
        "${crypto_src[@]}" -o "$out/routertest$station" &
    done
    wait
    echo "-- handheld"; "$out/routertest0"
    echo "-- station"; "$out/routertest1"
    ;;
  phone)
    # The Meshtastic phone-app protocol (src/phone/) against the real router + fake radio
    "${cxx[@]}" -I"$fw/src/phone" "$here/phontest.cpp" "$fw"/src/phone/{phone,phone_proto}.cpp "$fw"/src/mesh/{mesh,proto}.cpp \
      "$fw"/src/settings.cpp "${crypto_src[@]}" -o "$out/phontest"
    "$out/phontest"
    ;;
  beacon)
    # The deep-sleep beacon decisions (src/beacon_logic.cpp) + a day's replay
    "${cxx[@]}" "$here/beacontest.cpp" "$fw"/src/beacon_logic.cpp -o "$out/beacontest"
    "$out/beacontest"
    ;;
  *)
    echo "usage: $0 screens | gauge [n|c|s|g] [offset] | mesh | phone | beacon" >&2
    exit 1
    ;;
esac
