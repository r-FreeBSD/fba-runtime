#!/bin/sh
set -eu
mkdir -p build
cc -O2 -Wall -Wextra -Werror -fobjc-runtime=gnustep-2.0 -I/usr/local/include \
  main.m ../languages/probe.c -L/usr/local/lib -lobjc -o build/hello-objective-c
