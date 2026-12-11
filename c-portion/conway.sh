#!/bin/bash

sudo nice -n -20 taskset -c 0,2,4 ./cbench conway "$@"
