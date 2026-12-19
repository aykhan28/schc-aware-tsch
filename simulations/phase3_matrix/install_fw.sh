#!/bin/sh
# Compile command of the generated scenarios: instead of rebuilding node.c,
# copy the prebuilt image ($1) to the library name Cooja expects ($LIBNAME is
# "$(BUILD_DIR_BOARD)/mtype<N>.cooja"). Runs in the directory of the run.
set -e
mkdir -p build/cooja
cp "$1" "build/cooja/${LIBNAME##*/}"
