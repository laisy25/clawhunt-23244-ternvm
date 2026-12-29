# TernVM

TernVM is a small dynamically typed stack bytecode virtual machine written in
C11.  It has 64-bit wrapping integers, IEEE-754 doubles, immutable strings,
mutable arrays, functions with local slots, globals, and a mark-and-sweep
garbage collector.  Programs use a readable assembly-like syntax (`.tern`).

The VM is intentionally compact and self-contained: it uses only the C
standard library and `-lm`.

## Build and run

```bash
make                          # build build/tern
./build/tern program.tern     # run one program
make test                     # public tests (normal + GC stress)
make test-candidate           # tests added under tests/added/
make bench                    # public benchmark timings
TERN_GC_STRESS=1 ./build/tern program.tern
```

## Layout

```
src/            VM, loader, values, objects, GC, CLI
docs/isa.md     instruction and value semantics
tests/          public conformance programs and expected stdout
tests/added/    candidate-added tests
bench/          public benchmark programs and timing helper
```

## Language in brief

A program is a sequence of `.func <name> <arity> <nlocals> ... .end`
definitions.  The entry point is `main`, which takes no arguments.  Each
instruction line is `OPCODE [operands]`; labels are written `name:` on their
own line.  `#` and `;` start comments outside strings.

```
.func main 0 1
  CONST_INT 0
  STORE 0
loop:
  LOAD 0
  CONST_INT 10
  LT
  JZ done
  LOAD 0
  PRINT
  LOAD 0
  CONST_INT 1
  ADD
  STORE 0
  JMP loop
done:
  CONST_NIL
  RET
.end
```

See `docs/isa.md` for the complete semantics, including numeric edge cases,
equality, printing, errors, and the `TERN_GC_STRESS` mode.
