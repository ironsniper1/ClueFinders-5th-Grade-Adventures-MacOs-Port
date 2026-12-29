#!/bin/bash
# Runs every script in the script engine alone, with every game class stubbed, and lists what the scripts ask for.
# usage: tests/all_scripts.sh <game folder>
[ -d "$1/scripts" ] || { echo "usage: $0 <game folder>"; exit 2; }
game="$(cd "$1" && pwd)"
cd "$(dirname "$0")/.." && make -s build/mpsrun || exit 1
mkdir -p out
: > out/needed.txt
for f in "$game"/scripts/*.[mM][pP][sS]; do
    log=$(build/mpsrun "$f" 2>&1)
    printf '%-14s %s | %s\n' "$(basename "$f")" "$(echo "$log" | grep '^main thread')" "$(echo "$log" | grep '^stats')"
    echo "$log" | grep '^vm: ' >> out/needed.txt
done
echo
echo "== asked for by the scripts, most used first =="
sed 's/^vm: //' out/needed.txt | sort | uniq -c | sort -rn
