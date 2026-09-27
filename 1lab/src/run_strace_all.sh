#!/usr/bin/env bash
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
out="$(mktemp -d)"
printf 'Каталог для логов: %s\n' "$out"

cp -R -- "$root"/[1-6]_lab_* "$scratch/"

trace() {
    local name="$1"
    shift
    strace -f -y -s 300 -o "$out/$name.log" "$@"
}

(cd "$scratch/1_lab_trees"; make -s; trace trees ./main < cmd.txt)
(cd "$scratch/2_lab_sorts"; make -s; trace sorts ./main < cmd.txt)
(cd "$scratch/3_lab_calc"; make -s; trace calc ./main < cmd.txt)
(cd "$scratch/4_lab_avl"; make -s; trace avl ./avl_tree < cmd.txt)
(
    cd "$scratch/5_lab_graphs"
    gcc -O0 -o main src/main.c src/kruskal.c -Isrc
    trace graphs ./main < cmd.txt
)
(
    cd "$scratch/6_lab_bash"
    mkdir demo
    cd demo
    touch -a -d '30 days ago' a.log b.log
    printf 'y\n' > cmd.txt
    trace bash bash ../delete_files.sh .log 7 < cmd.txt
)
