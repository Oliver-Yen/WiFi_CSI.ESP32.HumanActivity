#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${TMPDIR:-/tmp}/esp32csigain-host-tests"
mkdir -p "$BUILD_DIR"

c++ -std=c++11 -Wall -Wextra -Werror \
  -I"$ROOT/src" \
  "$ROOT/tests/test_signal_math.cpp" \
  "$ROOT/src/CSIMath.cpp" \
  "$ROOT/src/CSIPositionEstimator.cpp" \
  -lm -o "$BUILD_DIR/test_signal_math"
"$BUILD_DIR/test_signal_math"

for target in ESP32 ESP32S3 ESP32C3 ESP32C6; do
  common=(
    -std=gnu++11 -Wall -Wextra -Werror -Wno-missing-field-initializers
    -I"$ROOT/tests/stubs" -I"$ROOT/src"
    -DCONFIG_IDF_TARGET_${target}=1
  )

  # Target-specific compile check with lightweight IDF/FreeRTOS stubs.
  c++ "${common[@]}" -c "$ROOT/src/ESP32CSIGAIN.cpp" \
    -o "$BUILD_DIR/ESP32CSIGAIN_${target}.o"

  # Exercise the receiver callback, queue, Ping setup, feature pipeline and JSON.
  c++ "${common[@]}" \
    "$ROOT/tests/test_receiver_mock.cpp" \
    "$ROOT/src/ESP32CSIGAIN.cpp" \
    "$ROOT/src/CSIMath.cpp" \
    "$ROOT/src/CSIPositionEstimator.cpp" \
    -lm -o "$BUILD_DIR/test_receiver_${target}"
  JSON_OUTPUT="$("$BUILD_DIR/test_receiver_${target}")"
  printf '%s\n' "$JSON_OUTPUT" | python3 -c \
    'import json,sys; d=json.load(sys.stdin); assert d["has_frame"] is True; assert d["source_mac"] == "01:02:03:04:05:06"; assert d["position"]["valid"] is True; assert 1 <= d["activity_percent"] <= 100; assert len(d["iq"]) == 64'
  echo "Receiver/JSON mock integration ${target}: PASS"
done
