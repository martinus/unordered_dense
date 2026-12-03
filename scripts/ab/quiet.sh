#!/usr/bin/env bash
# Is the machine quiet enough to time something? Run it before a timed run and again after, and
# keep both outputs with the numbers. Prints the load, every process using more than 5% of a core
# right now, and the running systemd-run units (the owner's long jobs run as those).
#
# `ps`'s %CPU is the average over a process's whole life, so it hides a job that just started and
# shows one that ended as busy; this reads top's second frame instead. On 2026-12-03 a lab.service
# that ended during a run (4 weeks of CPU in 22 h) cost a 17-minute rerun of realloc_vector.sh.
#
#   scripts/ab/quiet.sh        # exit 1 when a process uses more than half a core right now
set -u
uptime
# top prints the locale's decimal comma here (5,9), which awk would read as 5.
busy=$(top -bn2 -d1 -w 200 | awk '/^top -/{n++} n==2 && $1 ~ /^[0-9]+$/ {sub(",", ".", $9)} n==2 && $1 ~ /^[0-9]+$/ && $9+0 > 5 {printf "%7s %6s%%  %s\n", $1, $9, $12}')
echo "${busy:-  nothing above 5% of a core}"
systemctl --user list-units --no-legend --state=running 'run-*' '*.service' 2>/dev/null |
    awk '/\[systemd-run\]/{print "  running: " substr($0, 1, 150)}'
echo "$busy" | awk '$2+0 > 50 && $3 != "top"' | grep -q . && exit 1
exit 0
