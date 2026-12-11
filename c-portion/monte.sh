#!/bin/bash

sudo nice -n -20 taskset -c 0-5 ./cbench monte "$@"
