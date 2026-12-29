# TernVM instruction and value semantics

This document is the contract for the VM.  Hidden tests compare the exit code,
stdout, and stderr of a candidate build against the unmodified baseline, so
every observable behavior below must be preserved.

## Source format

* A file contains one or more function definitions:
  `.func <name> <arity> <nlocals>` ... `.end`.
* `<name>` matches `[A-Za-z_][A-Za-z0-9_]*`.  `main` must exist and have
  arity 0.
* Labels are written `name:` on their own line and are local to a function.
* Instructions are one per line.  `#` and `;` start a comment outside a
  double-quoted string.
* String literals support `\n`, `\t`, `\r`, `\\`, `\"`, `\0`, and `\xHH`.
* `CONST_INT` accepts signed 64-bit decimal integers.  `CONST_FLOAT` accepts
  values accepted by `strtod` (including `1e9`).
* A function body may fall off the end; this is a runtime error.

## Values

| Type | Representation | Truthiness |
| --- | --- | --- |
| nil | `VAL_NIL` | false |
| bool | `VAL_BOOL` | itself |
| int | signed 64-bit | always true |
| float | IEEE-754 double | always true |
| string | immutable byte sequence | always true |
| array | mutable sequence of values | always true |

Only `nil` and `false` are falsey.  `0` and the empty string are truthy.

### Numbers and arithmetic

* `ADD`, `SUB`, `MUL`: `int op int` wraps modulo 2^64 and returns an int.
  If either operand is a float, both are converted to double and the result is
  a float.  `ADD` also concatenates two strings.
* `DIV`: `int / int` truncates toward zero.  Division by integer zero is a
  runtime error.  `INT64_MIN / -1` yields `INT64_MIN` (wrapping).  If either
  operand is a float, IEEE-754 division is used (no error on zero).
* `MOD`: requires two ints.  Integer division by zero is a runtime error.
  `INT64_MIN % -1` is 0.  The result has the sign of the dividend.
* `NEG`: wraps ints and negates floats.
* `ADD`/`SUB`/`MUL`/`DIV` on non-numbers (other than string `ADD`) are runtime
  errors.  `MOD` on non-ints is a runtime error.
* Float formatting uses `%.17g` in the C locale.  NaN prints as `nan` or
  `-nan`, infinity as `inf` or `-inf`, and negative zero as `-0`.

### Comparison

* `EQ`/`NE`: numeric values compare numerically, including mixed int/float.
  Strings compare by byte content.  Arrays compare by identity.  Nil/bool
  compare by their own type.  Values of different types are not equal.  NaN is
  unequal to everything, including itself.
* `LT`/`LE`/`GT`/`GE` require two numbers or two strings.  Numbers use their
  ordinary order (NaN comparisons are false).  Strings use bytewise
  lexicographic order, with a shorter prefix smaller.
* Any other ordering comparison is a runtime error.

### Strings and arrays

* Strings are immutable.  `LEN` returns the byte length.  `GET_INDEX` with an
  int index returns a new one-byte string; the index must be in range.
* Arrays are mutable and have identity equality.  `NEW_ARRAY` pushes an empty
  array.  `APPEND` takes `[array, value]`, appends, and leaves `[array]`.
  `GET_INDEX` takes `[array, index]` and pushes the element.  `SET_INDEX`
  takes `[array, index, value]`, stores it, and leaves `[value]`.
* Array indices must be ints in `[0, length)`.  A string cannot be assigned
  into.
* Arrays may contain themselves; the collector handles cycles.

### Functions and calls

* `CALL <name> <argc>` pops `argc` arguments (the first argument is deepest
  on the stack) and pushes the callee's return value.  The argument count must
  equal the callee's arity; this is checked while loading.
* On entry, the first `arity` local slots hold the arguments; the remaining
  slots are initialized to nil.
* `LOAD <slot>` pushes a local, `STORE <slot>` pops into a local.
* `RET` pops the return value and discards any other values left on the
  callee's operand stack.  Return from `main` exits successfully.
* `HALT` exits immediately with success and ignores the rest of the program.
* At most 4096 call frames may be active.  The operand stack holds at most
  65,536 values.  Exceeding either limit is a runtime error.

### Globals

`GET_GLOBAL <name>` pushes a global; `SET_GLOBAL <name>` pops into a global.
All globals are initialized to nil.  Names are resolved while loading.

### Errors

* Runtime errors print `runtime error: <message> at line <N>` to stderr and
  exit with code 1.  Errors are reported at the line of the instruction that
  detected them.
* Load errors print `load error: <message>` (usually with `line <N>:`) to
  stderr and exit with code 2.
* Reaching the end of a function body without executing `RET` or `HALT` is a
  runtime error: `execution ran past end of function at line 0`.
* Successful programs exit with code 0.

## Bytecode overview

The source language has these instructions:

```
NOP POP DUP SWAP
CONST_NIL CONST_TRUE CONST_FALSE
CONST_INT CONST_FLOAT CONST_STRING
LOAD STORE GET_GLOBAL SET_GLOBAL
ADD SUB MUL DIV MOD NEG NOT
EQ NE LT LE GT GE
JMP JZ JNZ CALL RET HALT
LEN NEW_ARRAY APPEND GET_INDEX SET_INDEX PRINT
```

The loader may internally rewrite instruction sequences (for example into
superinstructions); that is an implementation detail.  The observable
semantics are exactly those above.

## Garbage collection

Objects (strings and arrays) are allocated on the heap and reclaimed by a
mark-and-sweep collector.  Normal mode collects when allocated bytes exceed a
threshold.  Setting `TERN_GC_STRESS=1` makes the VM collect before every
object allocation; used for testing that every live value is reachable from
a root.  Programs must produce identical output in both modes.

Roots include the operand stack, every active frame's local slots, globals,
and constant pools of all functions.

## Environment

The build uses `gcc -O2 -std=gnu11 -Wall -Wextra` and links only with `-lm`.
No network is required at build or run time.
