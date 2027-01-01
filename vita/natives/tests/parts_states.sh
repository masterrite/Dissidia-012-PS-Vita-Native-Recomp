#!/bin/bash
# Random states for 0x088DBE64 through difftest: the generated code (REFERENCE.so, no natives) against
# the hand-written one (NATIVES.so), from FROM to TO, on a captured state's RAM (any state_*.bin).
#   parts_states.sh DIFFTEST REFERENCE.so NATIVES.so BASE_STATE FROM TO
# The libraries are built with PortableKit/tools/difftest/build.sh from the generated code (not in the
# source tree); captured states hold game RAM and stay local.
set -u
difftest=$1; reference=$2; natives=$3; base=$4; from=$5; to=$6
here=$(cd "$(dirname "$0")" && pwd)
state=$(mktemp /tmp/parts_state.XXXXXX)
bad=0; n=0
for s in $(seq "$from" "$to"); do
  python3 "$here/parts_states.py" "$base" "$state" "$s" || exit 1
  out=$("$difftest" "$reference" "$natives" --state "$state" --abi-vfpu --only 0x088DBE64 --trials 1 2>&1)
  n=$((n+1))
  if ! echo "$out" | grep -q "0 of 1 functions differ"; then
    bad=$((bad+1)); [ $bad -le 3 ] && echo "seed $s: $(echo "$out" | grep -m1 -E 'DIFF|differ')"
  fi
done
rm -f "$state"
echo "parts_states: $n states, $bad different"
