# Generator hooks (`PSPRECOMP_HOOKS_FILE`)

A hook is hand-written host code that `psp_recomp` places at a label of the
generated code. A port uses it to replace or observe one block of a guest
function without editing generated files by hand, so the hook survives every
regeneration, whatever register-locals mode the corpus uses.

## The file

```ini
# comments start with # or ;
[hook 0x089B1B30]
kind = replace            ; or observe
resume = 0x089B1BA8       ; replace only: where result 1 continues
include = d012_map_record.hpp   ; may be repeated
guard = portablekit::bench::map_low().on()
call = d012::map_low_hook(ctx, aot_mem)
installed = portablekit::bench::map_low().mark_installed()   ; optional
corpus = recomp           ; optional: the corpus (--prefix) it belongs to; default recomp
```

Several hooks may name the same address; they run in file order.

## What is generated

Each hook becomes one statement right after the line that defines its label.
In a loop region that line also holds the fast label (`FL_...`), so the hook
runs however the label is reached.

* **observe**: `if (guard) { call; }`. The call may read guest registers
  through `PSPRECOMP_HOOK_GPR(n)` (a local in register-locals modes, otherwise
  `ctx.gpr[n]`). It must not change guest state, nor
  `CorpusRuntime::fast_loops_`: the generated loop code relies on that
  setting changing only inside a call (see its comment in `corpus_abi.hpp`).
* **replace**: `if (guard) { <store every register local to ctx>; int r = call;
  if (r == 1) goto <resume>; if (r == 2) return; <reload> }`. The call sees and
  may change the complete guest state in `ctx`. It returns 0 to go on with the
  generated code, 1 to continue at `resume` (which must be in the same
  function), or 2 to return with `ctx.pc` set.

The guard is evaluated before anything is stored, so a hook that is off costs
one test. Keep it cheap, and read registers in it only through
`PSPRECOMP_HOOK_GPR`.

`installed` statements run once at start-up (a static initialiser in each
file that has the hook), so the program can tell which hooks its corpus
really contains. `portablekit::bench::Switch` uses this: a switch whose hook
is missing stays off and says so in the menu.

## Errors

Generation fails rather than silently dropping a hook when:

* a hook for this corpus matches no label;
* a replace hook's resume label is not in the same function;
* the file has unknown keys or repeats a key; or
* `PSPRECOMP_VFPU_LOCALS` is on (the store does not cover VFPU locals).

## Corpora generated before hooks existed

`tools/apply_hooks.py <hooks file> <generated dir>` writes the same text into
an existing corpus. It takes out the hooks already there first, so it can be
run again, and it writes nothing unless every file succeeds. `--check` only
verifies. `tests/loop_locals/run.py` checks that its output is byte-identical
to the generator's, and that hooks inside loop regions match the interpreter
with fast loops on and off.

`codegen_main.cpp` (`hook_statement`, `insert_hooks`) and `apply_hooks.py`
must change together.
