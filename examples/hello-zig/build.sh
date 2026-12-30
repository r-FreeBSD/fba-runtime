#!/bin/sh
set -eu
mkdir -p build
zig build-exe main.zig ../languages/probe.c -lc -O ReleaseSafe -femit-bin=build/hello-zig
cp "/usr/local/share/licenses/$(pkg query '%n-%v' zig015)/MIT" build/Zig-LICENSE
