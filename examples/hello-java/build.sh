#!/bin/sh
set -eu
mkdir -p build
/usr/local/openjdk21/bin/javac --release 21 -d build Hello.java
cc -O2 -Wall -Wextra -Werror launcher.c -o build/hello-java
