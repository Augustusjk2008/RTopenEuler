#!/bin/bash
# native_session.sh BIN DIR: main program + set + monitor + dump in separate processes
mkdir -p "$2"; cd "$2"; export MB_DDF_SHM_NAME=/APPTPL_$(basename "$2")
timeout 60 "$1" run 9 > main.log 2>&1 & p=$!
sleep 4; "$1" set 45; echo "set exit $?"; "$1" monitor 2; echo "monitor exit $?"
wait $p; echo "main exit $?"; cut -c1-190 main.log; "$1" dump "$(dirname "$1")/rk1_app.sdl" 3000 2; echo "dump exit $?"
