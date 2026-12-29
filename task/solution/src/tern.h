/*
 * TernVM — a small dynamically typed stack bytecode virtual machine.
 *
 * This file is part of the TernVM task baseline.  It is original code written
 * for this benchmark task and is released under the MIT license.
 */
#ifndef TERN_H
#define TERN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define TERN_VERSION "0.1.0"
#define FRAMES_MAX 4096
#define STACK_MAX 65536
#define LOCALS_MAX 65536

typedef struct Obj Obj;
typedef struct ObjString ObjString;
typedef struct ObjArray ObjArray;
typedef struct VM VM;

/* ------------------------------------------------------------------ */
/* Values                                                              */
/* ------------------------------------------------------------------ */

typedef enum {
    VAL_NIL,
    VAL_BOOL,
    VAL_INT,
    VAL_FLOAT,
    VAL_OBJ
} ValueType;

typedef struct {
    ValueType type;
    union {
        bool boolean;
        int64_t integer;
        double number;
        Obj *obj;
    } as;
} Value;

#define NIL_VAL ((Value){VAL_NIL, {0}})
#define BOOL_VAL(b) ((Value){VAL_BOOL, {.boolean = (b)}})
#define INT_VAL(i) ((Value){VAL_INT, {.integer = (i)}})
#define FLOAT_VAL(d) ((Value){VAL_FLOAT, {.number = (d)}})
#define OBJ_VAL(o) ((Value){VAL_OBJ, {.obj = (Obj *)(o)}})

#define IS_NIL(v) ((v).type == VAL_NIL)
#define IS_BOOL(v) ((v).type == VAL_BOOL)
#define IS_INT(v) ((v).type == VAL_INT)
#define IS_FLOAT(v) ((v).type == VAL_FLOAT)
#define IS_OBJ(v) ((v).type == VAL_OBJ)
#define IS_NUMBER(v) (IS_INT(v) || IS_FLOAT(v))

/* ------------------------------------------------------------------ */
/* Heap objects                                                        */
/* ------------------------------------------------------------------ */

typedef enum {
    OBJ_STRING,
    OBJ_ARRAY
} ObjType;

struct Obj {
    ObjType type;
    bool marked;
    size_t size;
    Obj *next;
};

struct ObjString {
    Obj obj;
    int length;
    uint32_t hash;
    char *chars;
};

struct ObjArray {
    Obj obj;
    int count;
    int capacity;
    Value *values;
};

/* ------------------------------------------------------------------ */
/* Bytecode                                                            */
/* ------------------------------------------------------------------ */

typedef enum {
    OP_NOP,
    OP_CONST_NIL,
    OP_CONST_TRUE,
    OP_CONST_FALSE,
    OP_CONST_INT,
    OP_CONST_FLOAT,
    OP_CONST_STRING,
    OP_POP,
    OP_DUP,
    OP_SWAP,
    OP_LOAD,
    OP_STORE,
    OP_GET_GLOBAL,
    OP_SET_GLOBAL,
    OP_ADD,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_NEG,
    OP_NOT,
    OP_EQ,
    OP_NE,
    OP_LT,
    OP_LE,
    OP_GT,
    OP_GE,
    OP_JMP,
    OP_JZ,
    OP_JNZ,
    OP_CALL,
    OP_RET,
    OP_HALT,
    OP_LEN,
    OP_NEW_ARRAY,
    OP_APPEND,
    OP_GET_INDEX,
    OP_SET_INDEX,
    OP_PRINT,
    /* Internal fused opcodes emitted by the loader peephole pass. */
    OP_ADD_LOCAL_IMM,
    OP_SUB_LOCAL_IMM,
    OP_MUL_LOCAL_IMM,
    OP_ADD_LOCAL_IMM_STORE,
    OP_SUB_LOCAL_IMM_STORE,
    OP_LT_LOCAL_IMM,
    OP_LE_LOCAL_IMM,
    OP_GT_LOCAL_IMM,
    OP_GE_LOCAL_IMM,
    OP_EQ_LOCAL_IMM,
    OP_NE_LOCAL_IMM,
    OP_ADD_LOCALS,
    OP_SUB_LOCALS,
    OP_MUL_LOCALS,
    OP_ADD_GLOBAL_LOCAL,
    OP_ADD_CONST,
    OP_SUB_CONST,
    OP_MUL_CONST,
    OP_LT_CONST,
    OP_LE_CONST,
    OP_GT_CONST,
    OP_GE_CONST,
    OP_EQ_CONST,
    OP_NE_CONST,
    OP_ADD_LOCALS_STORE,
    OP_SUB_LOCALS_STORE,
    OP_MUL_LOCALS_STORE,
    OP_ADD_TO_LOCAL,
    OP_ADD_LOCAL_CONST,
    OP_SUB_LOCAL_CONST,
    OP_MUL_LOCAL_CONST,
    OP_MUL_ADD_TO_LOCAL,
    OP_INDEX_ADD_TO_LOCAL,
    OP_JLT_LOCAL_IMM,
    OP_JLE_LOCAL_IMM,
    OP_JGT_LOCAL_IMM,
    OP_JGE_LOCAL_IMM,
    OP_JEQ_LOCAL_IMM,
    OP_JNE_LOCAL_IMM,
    OP_ABORT,
    OP_COUNT
} OpCode;

/*
 * Layout of an instruction.  `a`, `b` and `c` are operand slots whose meaning
 * depends on the opcode (see docs/isa.md).  `line` is the source line used by
 * error messages.
 */
typedef struct {
    uint16_t op;
    uint16_t a;
    uint16_t b;
    int32_t c;
    int32_t line;
} Instr;

typedef struct {
    char *name;
    int arity;
    int nlocals;
    Instr *code;
    int code_count;
    int code_capacity;
    Value *constants;
    int const_count;
    int const_capacity;
} Function;

typedef struct {
    Function *function;
    Instr *ip;
    Value *locals;
    Value *stack_base;
} CallFrame;

struct VM {
    CallFrame frames[FRAMES_MAX];
    int frame_count;

    Value *stack;
    Value *sp;

    Value *locals_stack;
    Value *locals_top;

    Value *globals;
    int global_count;
    int global_capacity;

    Function **functions;
    int function_count;
    int function_capacity;

    Obj *objects;
    Obj **gray_stack;
    int gray_count;
    int gray_capacity;

    size_t bytes_allocated;
    size_t next_gc;
    bool gc_enabled;
    bool gc_stress;
    bool had_error;
    char error[512];
};

/* ------------------------------------------------------------------ */
/* Memory helpers (value.c)                                            */
/* ------------------------------------------------------------------ */

void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);

/* ------------------------------------------------------------------ */
/* Values (value.c)                                                    */
/* ------------------------------------------------------------------ */

const char *value_type_name(Value value);
bool value_is_falsey(Value value);
bool values_equal(Value a, Value b);
void value_print(FILE *out, Value value);
uint32_t hash_string(const char *chars, int length);

/* ------------------------------------------------------------------ */
/* Objects and GC (object.c)                                           */
/* ------------------------------------------------------------------ */

ObjString *copy_string(VM *vm, const char *chars, int length);
ObjString *concat_strings(VM *vm, ObjString *a, ObjString *b);
ObjArray *new_array(VM *vm);
void array_append(VM *vm, ObjArray *array, Value value);
ObjString *string_char_at(VM *vm, ObjString *string, int index);

void mark_value(VM *vm, Value value);
void mark_object(VM *vm, Obj *object);
void collect_garbage(VM *vm);
void free_all_objects(VM *vm);

/* ------------------------------------------------------------------ */
/* VM (vm.c)                                                           */
/* ------------------------------------------------------------------ */

void vm_init(VM *vm);
void vm_free(VM *vm);
int tern_step(VM *vm);
bool vm_run(VM *vm, Function *entry);
void vm_error(VM *vm, int line, const char *message);
void vm_errorf(VM *vm, int line, const char *format, ...);

/* ------------------------------------------------------------------ */
/* Loader (loader.c)                                                   */
/* ------------------------------------------------------------------ */

Function *load_program(VM *vm, const char *path, char *error, size_t error_size);

#endif /* TERN_H */
