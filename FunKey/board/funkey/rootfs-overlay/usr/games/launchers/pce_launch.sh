#!/bin/sh

# Launch the process in background, record the PID into a file, wait
# for the process to terminate and erase the recorded PID
/usr/local/games/picoarch /usr/games/mednafen_pce_fast_libretro.so "$1"&
pid record $!
wait $!
rc=$?
pid erase
exit $rc
