#!/bin/bash
# vmq.sh NAME ARGS...: run.py with its results in res/NAME.*
K=$REPO/tmp/irtos-1.2.1-beta; n=$1; shift; exec timeout 1800 $K/../rk1-rtbench-venv/bin/python $K/vm/run.py $K/res/$n.txt "$@" > $K/res/$n.log 2>&1
