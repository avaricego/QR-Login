#!/bin/bash
set -e
cd "$(dirname "$0")"
mkdir -p out
CXX=x86_64-w64-mingw32-g++
FLAGS="-O2 -std=c++17 -Wall -Wno-unknown-pragmas -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00"
LIBS="-lole32 -luuid -lshlwapi -lsecur32 -ladvapi32 -lbcrypt -lncrypt -lws2_32 -lgdi32 -luser32"
$CXX $FLAGS -shared -static -static-libgcc -static-libstdc++ -o out/QRLockCP.dll \
  src/dll.cpp src/provider.cpp src/core.cpp src/qr.cpp src/QRLockCP.def $LIBS -Wl,--subsystem,windows
x86_64-w64-mingw32-strip out/QRLockCP.dll
echo built
