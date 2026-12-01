#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

CXX="/opt/arm-tc/bin/arm-none-linux-gnueabihf-g++"
STRIP="/opt/arm-tc/bin/arm-none-linux-gnueabihf-strip"
READELF="/opt/arm-tc/bin/arm-none-linux-gnueabihf-readelf"

mkdir -p build/arm

echo "--- Building entrynav_diagd (static armhf) ---"
"$CXX" -O2 -Wall -Wextra -std=c++14 -march=armv7-a -mfpu=neon -mfloat-abi=hard -static -pthread \
  daemon/main.cpp daemon/uds_transport.cpp daemon/diag_client.cpp -o build/arm/entrynav_diagd
"$STRIP" build/arm/entrynav_diagd

echo "--- Building libFaultCodes.so (armhf) ---"
"$CXX" -O2 -Wall -Wextra -std=c++14 -march=armv7-a -mfpu=neon -mfloat-abi=hard \
  -fPIC -shared -fvisibility=hidden -fvisibility-inlines-hidden -fno-exceptions -fno-rtti \
  -static-libstdc++ -static-libgcc -Wl,--allow-shlib-undefined -Wl,-soname,libFaultCodes.so \
  plugins/common/bmw_framework.cpp plugins/FaultCodes/FaultCodes.cpp -o build/arm/libFaultCodes.so
"$STRIP" --strip-unneeded build/arm/libFaultCodes.so

echo "--- Building libBoostDeck.so (armhf) ---"
"$CXX" -O2 -Wall -Wextra -std=c++14 -march=armv7-a -mfpu=neon -mfloat-abi=hard \
  -fPIC -shared -fvisibility=hidden -fvisibility-inlines-hidden -fno-exceptions -fno-rtti \
  -static-libstdc++ -static-libgcc -Wl,--allow-shlib-undefined -Wl,-soname,libBoostDeck.so \
  plugins/common/bmw_framework.cpp plugins/BoostDeck/BoostDeck.cpp -o build/arm/libBoostDeck.so
"$STRIP" --strip-unneeded build/arm/libBoostDeck.so

echo "--- Checking GLIBC symbol versions in .so ---"
"$READELF" -V build/arm/libFaultCodes.so | grep -E 'Name: GLIBC_' || true
"$READELF" -V build/arm/libBoostDeck.so | grep -E 'Name: GLIBC_' || true
"$READELF" -D -s build/arm/libFaultCodes.so | grep pluginAppInfo || true
file build/arm/entrynav_diagd build/arm/libFaultCodes.so build/arm/libBoostDeck.so
