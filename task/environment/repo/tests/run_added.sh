#!/bin/bash
# Run candidate-added tests.  Each <name>.tern must have a <name>.expected.
set -u
cd "$(dirname "$0")/.."
bin=./build/tern
tmp=$(mktemp)
err=$(mktemp)
fail=0
count=0
for program in tests/added/*.tern; do
    [ -e "$program" ] || continue
    expected="${program%.tern}.expected"
    count=$((count + 1))
    for stress in 0 1; do
        if [ "$stress" = "1" ]; then
            TERN_GC_STRESS=1 "$bin" "$program" >"$tmp" 2>"$err"
        else
            "$bin" "$program" >"$tmp" 2>"$err"
        fi
        status=$?
        if [ "$status" -ne 0 ] || [ ! -f "$expected" ] ||
           ! cmp -s "$tmp" "$expected" || [ -s "$err" ]; then
            echo "FAIL $program (stress=$stress, exit=$status)"
            fail=1
        fi
    done
done
rm -f "$tmp" "$err"
if [ "$fail" -eq 0 ]; then
    echo "added tests: OK ($count programs, normal + GC stress)"
fi
exit "$fail"
