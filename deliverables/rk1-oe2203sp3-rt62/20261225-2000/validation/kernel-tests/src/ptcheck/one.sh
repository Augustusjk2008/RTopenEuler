#!/bin/bash
# one.sh NAME BATCH [APPEND]: mem.sh on that batch's image
cd "$(dirname "$(realpath "$0")")"; exec ../../rk1-rtbench-venv/bin/python ../vm/run.py $1.txt $2 --smp 2 --mem 2048 --append "$3" --dir vm --timeout 200 "vm/mem.sh $2"
