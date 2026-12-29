#!/bin/bash
# Trusted verifier entry point.  Always writes /logs/verifier/reward.txt.
set -uo pipefail

LOG_DIR=/logs/verifier
mkdir -p "$LOG_DIR"

# Keep a diff of the candidate for diagnosis.  build/ is intentionally ignored.
diff -ruN --exclude=build --exclude=.git /opt/baseline /app \
    > "$LOG_DIR/candidate.diff" 2> "$LOG_DIR/diff.err" || true

python3 /tests/verify.py > "$LOG_DIR/verify.log" 2>&1
status=$?

if [ ! -f "$LOG_DIR/reward.txt" ]; then
    echo "0" > "$LOG_DIR/reward.txt"
fi
if [ "$status" -ne 0 ]; then
    echo "0" > "$LOG_DIR/reward.txt"
fi

cat "$LOG_DIR/reward.txt"
exit 0
