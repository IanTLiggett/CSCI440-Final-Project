#!/bin/bash

exec sudo nice -n -20 taskset -c 0,2,4 "$(dirname -- "${BASH_SOURCE[0]}")/target/release/rust-portion" matrix "$@"
