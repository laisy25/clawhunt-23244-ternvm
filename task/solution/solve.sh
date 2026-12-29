#!/bin/bash
set -euo pipefail

cd /app
cp -a /solution/src/. /app/src/
rm -f /app/src/step.c
mkdir -p /app/tests/added
cp -a /solution/tests/added/. /app/tests/added/
cp /solution/NOTES.md /app/NOTES.md

make test
make test-candidate
