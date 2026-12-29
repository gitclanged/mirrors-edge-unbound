#!/bin/bash
# Run from a Visual Studio development shell. Usage: dis.sh startva endva
set -eo pipefail
exe=$("${UNBOUND_PYTHON:-python}" "$(dirname "$0")/unbound_paths.py")
export MSYS_NO_PATHCONV=1
dumpbin.exe /nologo /disasm:nobytes "/range:0x$1,0x$2" "${exe%$'\r'}" | sed -n '6,$p' | tr -d '\r'
