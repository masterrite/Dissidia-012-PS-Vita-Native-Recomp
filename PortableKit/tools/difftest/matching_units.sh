#!/usr/bin/env bash
# Prints the files of GENERATED_DIR that hold the same functions (by guest
# start address; names are renumbered between generations) as the given
# files of another generation, for building matching subsets:
#   matching_units.sh GENERATED_DIR OTHER_UNIT.cpp ...
set -euo pipefail
dir=$1
shift
starts() {
    awk '/^void register_[A-Za-z0-9_]*unit_[0-9]+\(CorpusRuntime &runtime\) \{/ {getline; if (match($0, /register_function\(0x[0-9A-F]+u,/)) print substr($0, RSTART, RLENGTH)}' "$@"
}
patterns=$(starts "$@" | sort -u)
for f in "$dir"/generated_unit_*.cpp; do
    if starts "$f" | grep -qxF "$patterns"; then echo "$f"; fi
done
