#!/bin/bash
set -eu
cd "$(dirname "$0")"
if ! command -v python3 >/dev/null; then
    echo 'Install Python 3.10 or newer from python.org, then reopen this file.'
    exit 1
fi
exec python3 ipocos.py --guided "$@"
