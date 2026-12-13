#!/bin/bash

make -s optimized || exit $?

sudo nice -n -20 taskset -c 0,2,4 ./build/optimized/cbench conway "$@"
