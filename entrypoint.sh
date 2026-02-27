#!/bin/sh
set -e

if [ $# -eq 0 ]; then
    exec sleep infinity
fi

exec /usr/local/bin/shmtester "$@"
