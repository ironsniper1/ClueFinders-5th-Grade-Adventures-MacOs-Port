#!/bin/bash
# Runs every scene of the game in the test build, in practice and in story mode, and lists script errors, unknown
# features (stubs) and memory faults.   usage: tests/all_scenes.sh <game folder> [ms of game time: 6000 or more, default 14500]
[ -d "$1/scripts" ] || { echo "usage: $0 <game folder> [ms]"; exit 2; }
[ "${2:-14500}" -ge 6000 ] || { echo "at least 6000 ms: the log gives its figures every 5 seconds"; exit 2; }
CF5_DATA="$(cd "$1" && pwd)"
CF5_END="${2:-14500}"
export CF5_DATA CF5_END
cd "$(dirname "$0")/.." && make -s headless || exit 1
mkdir -p out/scenes
one() {
    n="${1%.*}_$2"
    [ "$2" = story ] && export CF5_WORLD="inGame:1,visitedCount.HUB:1,visitedCount.${1%.*}:1"
    build/cf5-headless "$1" > "out/scenes/$n.log" 2>&1
    code=$?
    faults=$(grep -cE 'Sanitizer|runtime error' "out/scenes/$n.log")
    echo "$n: exit $code, memory faults $faults, $(grep 'script:' "out/scenes/$n.log" | tail -1 | sed 's/.*native calls, //')"
}
export -f one
(cd "$CF5_DATA/scripts" && ls | grep -i '\.mps$') | while read -r f; do echo "$f practice"; echo "$f story"; done |
    xargs -P "$(getconf _NPROCESSORS_ONLN)" -L 1 bash -c 'one "$0" "$1"' | sort | tee out/scenes.txt
echo "$(grep -c 'exit 0, memory faults 0, .* 0 errors' out/scenes.txt) of $(wc -l < out/scenes.txt) runs without errors"
