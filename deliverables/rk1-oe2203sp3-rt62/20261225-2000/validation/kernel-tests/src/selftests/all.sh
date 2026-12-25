#!/bin/bash
# all.sh: run.sh, then the last lines of every test's output
cd "$(dirname "$0")"; t=$SECONDS; bash run.sh; echo "=== $((SECONDS - t)) s"; cd out; for f in *; do echo "=== $f"; tail -n 15 "$f" | cut -c1-200; done
