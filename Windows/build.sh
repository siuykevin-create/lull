#!/bin/zsh
# Builds Lull.exe on a Mac, or anywhere else Zig runs. Set ZIG if it is not on the path.
set -e
cd "${0:A:h}"
zig=${ZIG:-zig}
sound=../Source/Sources/LullSound                      # the same sound engine as the Mac version
out=build
mkdir -p $out
flags=(-target x86_64-windows-gnu -O2 -DNDEBUG -DUNICODE -D_UNICODE -I$sound/include -Isrc -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
parts=()
$zig cc $flags -std=c11 -c $sound/ambient.c -o $out/ambient.o; parts+=$out/ambient.o
for f in src/*.cpp; do $zig c++ $flags -std=c++20 -fno-exceptions -fno-rtti -c $f -o $out/${f:t:r}.o; parts+=$out/${f:t:r}.o; done
$zig rc /:target x86_64 /fo $out/Lull.res -- res/Lull.rc
libs=(-ld3d11 -ldxgi -ldcomp -ldwmapi -lgdiplus -lgdi32 -lole32 -loleaut32 -loleacc -lavrt -lcomctl32 -lshcore -luser32 -ladvapi32 -luuid)
$zig c++ $flags -s -municode -Wl,--subsystem,windows $parts $out/Lull.res $libs -o $out/Lull.exe
rm -f $out/*.pdb(N)
if [[ $1 == check ]]; then                             # the test tool, which is never shipped
  $zig c++ $flags -std=c++20 check/check.cpp ${parts:#*main.o} $libs -o $out/check.exe
fi
