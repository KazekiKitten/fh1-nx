#!/bin/bash
# Sends the benchmark to a console showing Sphaira or hbmenu's NetLoader, waits for it and prints its results.
#   usage: run.sh <console ip> [swkit command]
IP=$1; SW=${2:-python3 $HOME/Port/nx-autodev/tools/swkit.py --host $IP}; cd "$(dirname "$0")"; O=build/result.txt; rm -f $O
timeout 40 nxlink -a $IP fh1gpubench.nro > build/nxlink.txt 2>&1 || { tail -2 build/nxlink.txt; exit 1; }
for i in $(seq 1 50); do sleep 1; $SW get switch/fh1gpubench.txt $O > /dev/null 2>&1; grep -q "BENCH done" $O 2>/dev/null && break; done
cat $O
