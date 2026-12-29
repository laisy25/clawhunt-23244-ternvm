/* TernVM interpreter. */
#include "tern.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

void vm_error(VM *vm, int line, const char *message) {
    if (vm->had_error) return;
    vm->had_error = true;
    snprintf(vm->error, sizeof(vm->error),
             "runtime error: %s at line %d", message, line);
}

void vm_errorf(VM *vm, int line, const char *format, ...) {
    if (vm->had_error) return;
    char message[320];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    vm_error(vm, line, message);
}

void vm_init(VM *vm) {
    memset(vm, 0, sizeof(*vm));
    vm->stack = (Value *)xcalloc(STACK_MAX, sizeof(Value));
    vm->sp = vm->stack;
    vm->locals_stack = (Value *)xcalloc(LOCALS_MAX, sizeof(Value));
    vm->locals_top = vm->locals_stack;
    vm->next_gc = 64 * 1024;
}

void vm_free(VM *vm) {
    for (int i = 0; i < vm->function_count; i++) {
        Function *function = vm->functions[i];
        free(function->name);
        free(function->code);
        free(function->constants);
        free(function);
    }
    free(vm->functions);
    free(vm->globals);
    free(vm->stack);
    free(vm->locals_stack);
    free_all_objects(vm);
}

static bool is_int(Value value) {
    return value.type == VAL_INT;
}

static bool is_number(Value value) {
    return value.type == VAL_INT || value.type == VAL_FLOAT;
}

static bool is_object_type(Value value, ObjType type) {
    return value.type == VAL_OBJ && value.as.obj->type == type;
}

static double as_double(Value value) {
    return value.type == VAL_INT ? (double)value.as.integer : value.as.number;
}

static int compare_strings(ObjString *a, ObjString *b) {
    int length = a->length < b->length ? a->length : b->length;
    int comparison = memcmp(a->chars, b->chars, (size_t)length);
    if (comparison != 0) return comparison;
    if (a->length < b->length) return -1;
    if (a->length > b->length) return 1;
    return 0;
}

static bool arithmetic_result(VM *vm, Value a, Value b, uint16_t op,
                              Value *result, int line) {
    if (op == OP_ADD) {
        if (is_int(a) && is_int(b)) {
            *result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                        (uint64_t)b.as.integer));
            return true;
        }
        if (is_number(a) && is_number(b)) {
            *result = FLOAT_VAL(as_double(a) + as_double(b));
            return true;
        }
        if (is_object_type(a, OBJ_STRING) && is_object_type(b, OBJ_STRING)) {
            *result = OBJ_VAL(concat_strings(
                vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
            return true;
        }
        vm_errorf(vm, line, "cannot add %s and %s", value_type_name(a),
                  value_type_name(b));
        return false;
    }
    if (!is_number(a) || !is_number(b)) {
        vm_errorf(vm, line, "cannot %s %s and %s",
                  op == OP_SUB ? "subtract" : "multiply",
                  value_type_name(a), value_type_name(b));
        return false;
    }
    if (is_int(a) && is_int(b)) {
        if (op == OP_SUB) {
            *result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                        (uint64_t)b.as.integer));
        } else {
            *result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                        (uint64_t)b.as.integer));
        }
    } else {
        *result = FLOAT_VAL(op == OP_SUB ? as_double(a) - as_double(b)
                                         : as_double(a) * as_double(b));
    }
    return true;
}

static bool comparison_result(VM *vm, Value a, Value b, uint16_t op,
                              Value *result, int line) {
    if (op == OP_EQ || op == OP_NE) {
        bool equal = values_equal(a, b);
        *result = BOOL_VAL(op == OP_EQ ? equal : !equal);
        return true;
    }
    bool value = false;
    if (is_int(a) && is_int(b)) {
        if (op == OP_LT) value = a.as.integer < b.as.integer;
        else if (op == OP_LE) value = a.as.integer <= b.as.integer;
        else if (op == OP_GT) value = a.as.integer > b.as.integer;
        else value = a.as.integer >= b.as.integer;
    } else if (is_number(a) && is_number(b)) {
        double left = as_double(a);
        double right = as_double(b);
        if (op == OP_LT) value = left < right;
        else if (op == OP_LE) value = left <= right;
        else if (op == OP_GT) value = left > right;
        else value = left >= right;
    } else if (is_object_type(a, OBJ_STRING) && is_object_type(b, OBJ_STRING)) {
        int comparison = compare_strings((ObjString *)a.as.obj,
                                         (ObjString *)b.as.obj);
        if (op == OP_LT) value = comparison < 0;
        else if (op == OP_LE) value = comparison <= 0;
        else if (op == OP_GT) value = comparison > 0;
        else value = comparison >= 0;
    } else {
        vm_errorf(vm, line, "cannot compare %s and %s", value_type_name(a),
                  value_type_name(b));
        return false;
    }
    *result = BOOL_VAL(value);
    return true;
}

bool vm_run(VM *vm, Function *entry) {
    vm->gc_enabled = true;
    vm->gc_stress = getenv("TERN_GC_STRESS") != NULL;
    vm->had_error = false;
    vm->frame_count = 0;
    vm->sp = vm->stack;

    CallFrame *frame = &vm->frames[vm->frame_count++];
    frame->function = entry;
    frame->ip = entry->code;
    vm->locals_top = vm->locals_stack;
    frame->locals = vm->locals_top;
    vm->locals_top += entry->nlocals;
    for (int i = 0; i < entry->nlocals; i++) frame->locals[i] = NIL_VAL;
    frame->stack_base = vm->sp;

    Instr *ip = frame->ip;
    Instr in;
    Value *sp = vm->sp;

#define PUSH(value)                                                          \
    do {                                                                     \
        if (sp >= vm->stack + STACK_MAX) {                                   \
            vm_error(vm, in.line, "stack overflow");                         \
            vm->sp = sp;                                                     \
            return false;                                                    \
        }                                                                    \
        *sp++ = (value);                                                     \
    } while (0)

#define NEED(count)                                                          \
    do {                                                                     \
        if ((size_t)(sp - frame->stack_base) < (size_t)(count)) {            \
            vm_error(vm, in.line, "stack underflow");                        \
            vm->sp = sp;                                                     \
            return false;                                                    \
        }                                                                    \
    } while (0)

#define DISPATCH()                                                           \
    do {                                                                     \
        in = *ip++;                                                          \
        goto *dispatch_table[in.op];                                         \
    } while (0)

    void *dispatch_table[OP_COUNT] = {
        &&op_nop,
        &&op_const_nil,
        &&op_const_true,
        &&op_const_false,
        &&op_const_int,
        &&op_const_float,
        &&op_const_string,
        &&op_pop,
        &&op_dup,
        &&op_swap,
        &&op_load,
        &&op_store,
        &&op_get_global,
        &&op_set_global,
        &&op_add,
        &&op_sub,
        &&op_mul,
        &&op_div,
        &&op_mod,
        &&op_neg,
        &&op_not,
        &&op_eq,
        &&op_ne,
        &&op_lt,
        &&op_le,
        &&op_gt,
        &&op_ge,
        &&op_jmp,
        &&op_jz,
        &&op_jnz,
        &&op_call,
        &&op_ret,
        &&op_halt,
        &&op_len,
        &&op_new_array,
        &&op_append,
        &&op_get_index,
        &&op_set_index,
        &&op_print,
        &&op_add_local_imm,
        &&op_sub_local_imm,
        &&op_mul_local_imm,
        &&op_add_local_imm_store,
        &&op_sub_local_imm_store,
        &&op_lt_local_imm,
        &&op_le_local_imm,
        &&op_gt_local_imm,
        &&op_ge_local_imm,
        &&op_eq_local_imm,
        &&op_ne_local_imm,
        &&op_add_locals,
        &&op_sub_locals,
        &&op_mul_locals,
        &&op_add_global_local,
        &&op_add_const,
        &&op_sub_const,
        &&op_mul_const,
        &&op_lt_const,
        &&op_le_const,
        &&op_gt_const,
        &&op_ge_const,
        &&op_eq_const,
        &&op_ne_const,
        &&op_add_locals_store,
        &&op_sub_locals_store,
        &&op_mul_locals_store,
        &&op_add_to_local,
        &&op_add_local_const,
        &&op_sub_local_const,
        &&op_mul_local_const,
        &&op_mul_add_to_local,
        &&op_index_add_to_local,
        &&op_jlt_local_imm,
        &&op_jle_local_imm,
        &&op_jgt_local_imm,
        &&op_jge_local_imm,
        &&op_jeq_local_imm,
        &&op_jne_local_imm,
        &&op_abort
    };

    for (;;) {
        if (ip < frame->function->code ||
            ip >= frame->function->code + frame->function->code_count) {
            vm_error(vm, 0, "execution ran past end of function");
            vm->sp = sp;
            return false;
        }
        DISPATCH();
            op_nop:
                DISPATCH();
            op_const_nil:
                PUSH(NIL_VAL);
                DISPATCH();
            op_const_true:
                PUSH(BOOL_VAL(true));
                DISPATCH();
            op_const_false:
                PUSH(BOOL_VAL(false));
                DISPATCH();
            op_const_int:
            op_const_float:
            op_const_string:
                PUSH(frame->function->constants[in.c]);
                DISPATCH();
            op_pop:
                NEED(1);
                sp--;
                DISPATCH();
            op_dup: {
                NEED(1);
                Value value = sp[-1];
                PUSH(value);
                DISPATCH();
            }
            op_swap: {
                NEED(2);
                Value temporary = sp[-2];
                sp[-2] = sp[-1];
                sp[-1] = temporary;
                DISPATCH();
            }
            op_load:
                PUSH(frame->locals[in.c]);
                DISPATCH();
            op_store:
                NEED(1);
                frame->locals[in.c] = *--sp;
                DISPATCH();
            op_get_global:
                PUSH(vm->globals[in.c]);
                DISPATCH();
            op_set_global:
                NEED(1);
                vm->globals[in.c] = *--sp;
                DISPATCH();
            op_add: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) + as_double(b));
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
                } else {
                    vm_errorf(vm, in.line, "cannot add %s and %s",
                              value_type_name(a), value_type_name(b));
                    vm->sp = sp;
                    return false;
                }
                sp -= 2;
                PUSH(result);
                DISPATCH();
            }
            op_sub:
            op_mul: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                if (!is_number(a) || !is_number(b)) {
                    vm_errorf(vm, in.line, "cannot %s %s and %s",
                              in.op == OP_SUB ? "subtract" : "multiply",
                              value_type_name(a), value_type_name(b));
                    vm->sp = sp;
                    return false;
                }
                Value result;
                if (is_int(a) && is_int(b)) {
                    if (in.op == OP_SUB) {
                        result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                                   (uint64_t)b.as.integer));
                    } else {
                        result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                                   (uint64_t)b.as.integer));
                    }
                } else {
                    result = FLOAT_VAL(in.op == OP_SUB
                                           ? as_double(a) - as_double(b)
                                           : as_double(a) * as_double(b));
                }
                sp -= 2;
                PUSH(result);
                DISPATCH();
            }
            op_div: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                if (!is_number(a) || !is_number(b)) {
                    vm_errorf(vm, in.line, "cannot divide %s and %s",
                              value_type_name(a), value_type_name(b));
                    vm->sp = sp;
                    return false;
                }
                Value result;
                if (is_int(a) && is_int(b)) {
                    if (b.as.integer == 0) {
                        vm_error(vm, in.line, "division by zero");
                        vm->sp = sp;
                        return false;
                    }
                    if (a.as.integer == INT64_MIN && b.as.integer == -1) {
                        result = INT_VAL(INT64_MIN);
                    } else {
                        result = INT_VAL(a.as.integer / b.as.integer);
                    }
                } else {
                    result = FLOAT_VAL(as_double(a) / as_double(b));
                }
                sp -= 2;
                PUSH(result);
                DISPATCH();
            }
            op_mod: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                if (!is_int(a) || !is_int(b)) {
                    vm_error(vm, in.line, "modulo requires two ints");
                    vm->sp = sp;
                    return false;
                }
                if (b.as.integer == 0) {
                    vm_error(vm, in.line, "division by zero");
                    vm->sp = sp;
                    return false;
                }
                int64_t result_value;
                if (a.as.integer == INT64_MIN && b.as.integer == -1) {
                    result_value = 0;
                } else {
                    result_value = a.as.integer % b.as.integer;
                }
                sp -= 2;
                PUSH(INT_VAL(result_value));
                DISPATCH();
            }
            op_neg: {
                NEED(1);
                Value value = sp[-1];
                if (is_int(value)) {
                    sp[-1] = INT_VAL((int64_t)(0 - (uint64_t)value.as.integer));
                } else if (value.type == VAL_FLOAT) {
                    sp[-1] = FLOAT_VAL(-value.as.number);
                } else {
                    vm_errorf(vm, in.line, "cannot negate %s",
                              value_type_name(value));
                    vm->sp = sp;
                    return false;
                }
                DISPATCH();
            }
            op_not:
                NEED(1);
                sp[-1] = BOOL_VAL(value_is_falsey(sp[-1]));
                DISPATCH();
            op_eq:
            op_ne: {
                NEED(2);
                bool equal = values_equal(sp[-2], sp[-1]);
                if (in.op == OP_NE) equal = !equal;
                sp -= 2;
                PUSH(BOOL_VAL(equal));
                DISPATCH();
            }
            op_lt:
            op_le:
            op_gt:
            op_ge: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                bool result = false;
                if (is_int(a) && is_int(b)) {
                    if (in.op == OP_LT) result = a.as.integer < b.as.integer;
                    else if (in.op == OP_LE) result = a.as.integer <= b.as.integer;
                    else if (in.op == OP_GT) result = a.as.integer > b.as.integer;
                    else result = a.as.integer >= b.as.integer;
                } else if (is_number(a) && is_number(b)) {
                    double left = as_double(a);
                    double right = as_double(b);
                    if (in.op == OP_LT) result = left < right;
                    else if (in.op == OP_LE) result = left <= right;
                    else if (in.op == OP_GT) result = left > right;
                    else result = left >= right;
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    int comparison = compare_strings((ObjString *)a.as.obj,
                                                     (ObjString *)b.as.obj);
                    if (in.op == OP_LT) result = comparison < 0;
                    else if (in.op == OP_LE) result = comparison <= 0;
                    else if (in.op == OP_GT) result = comparison > 0;
                    else result = comparison >= 0;
                } else {
                    vm_errorf(vm, in.line, "cannot compare %s and %s",
                              value_type_name(a), value_type_name(b));
                    vm->sp = sp;
                    return false;
                }
                sp -= 2;
                PUSH(BOOL_VAL(result));
                DISPATCH();
            }
            op_jmp:
                ip = frame->function->code + in.c;
                DISPATCH();
            op_jz:
            op_jnz: {
                NEED(1);
                Value condition = *--sp;
                bool jump = in.op == OP_JZ ? value_is_falsey(condition)
                                           : !value_is_falsey(condition);
                if (jump) ip = frame->function->code + in.c;
                DISPATCH();
            }
            op_call: {
                Function *callee = vm->functions[in.c];
                int argc = in.a;
                NEED(argc);
                if (vm->frame_count >= FRAMES_MAX) {
                    vm_error(vm, in.line, "call depth exceeded");
                    vm->sp = sp;
                    return false;
                }
                Value *args = sp - argc;
                frame->ip = ip;
                if (vm->locals_top - vm->locals_stack + callee->nlocals >
                    LOCALS_MAX) {
                    vm_error(vm, in.line, "locals overflow");
                    vm->sp = sp;
                    return false;
                }
                CallFrame *next = &vm->frames[vm->frame_count++];
                next->function = callee;
                next->ip = callee->code;
                next->locals = vm->locals_top;
                vm->locals_top += callee->nlocals;
                for (int i = 0; i < callee->nlocals; i++) {
                    next->locals[i] = i < argc ? args[i] : NIL_VAL;
                }
                next->stack_base = args;
                sp = args;
                frame = next;
                ip = frame->ip;
                DISPATCH();
            }
            op_ret: {
                if (sp == frame->stack_base) {
                    vm_error(vm, in.line, "return without value");
                    vm->sp = sp;
                    return false;
                }
                Value result = *--sp;
                Value *base = frame->stack_base;
                vm->locals_top = frame->locals;
                vm->frame_count--;
                if (vm->frame_count == 0) {
                    vm->sp = vm->stack;
                    return true;
                }
                sp = base;
                *sp++ = result;
                frame = &vm->frames[vm->frame_count - 1];
                ip = frame->ip;
                DISPATCH();
            }
            op_halt:
                vm->sp = sp;
                return true;
            op_len: {
                NEED(1);
                Value value = sp[-1];
                if (is_object_type(value, OBJ_STRING)) {
                    sp[-1] = INT_VAL(((ObjString *)value.as.obj)->length);
                } else if (is_object_type(value, OBJ_ARRAY)) {
                    sp[-1] = INT_VAL(((ObjArray *)value.as.obj)->count);
                } else {
                    vm_errorf(vm, in.line, "length requires a string or array, got %s",
                              value_type_name(value));
                    vm->sp = sp;
                    return false;
                }
                DISPATCH();
            }
            op_new_array: {
                ObjArray *array = new_array(vm);
                PUSH(OBJ_VAL(array));
                DISPATCH();
            }
            op_append: {
                NEED(2);
                Value container = sp[-2];
                Value value = sp[-1];
                if (!is_object_type(container, OBJ_ARRAY)) {
                    vm_errorf(vm, in.line, "cannot append to %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return false;
                }
                array_append(vm, (ObjArray *)container.as.obj, value);
                sp--;
                DISPATCH();
            }
            op_get_index: {
                NEED(2);
                Value container = sp[-2];
                Value index = sp[-1];
                if (!is_int(index)) {
                    vm_error(vm, in.line, "index must be an int");
                    vm->sp = sp;
                    return false;
                }
                int64_t position = index.as.integer;
                if (is_object_type(container, OBJ_ARRAY)) {
                    ObjArray *array = (ObjArray *)container.as.obj;
                    if (position < 0 || position >= array->count) {
                        vm_error(vm, in.line, "index out of bounds");
                        vm->sp = sp;
                        return false;
                    }
                    Value result = array->values[position];
                    sp -= 2;
                    PUSH(result);
                } else if (is_object_type(container, OBJ_STRING)) {
                    ObjString *string = (ObjString *)container.as.obj;
                    if (position < 0 || position >= string->length) {
                        vm_error(vm, in.line, "index out of bounds");
                        vm->sp = sp;
                        return false;
                    }
                    ObjString *result =
                        string_char_at(vm, string, (int)position);
                    sp -= 2;
                    PUSH(OBJ_VAL(result));
                } else {
                    vm_errorf(vm, in.line, "cannot index %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return false;
                }
                DISPATCH();
            }
            op_set_index: {
                NEED(3);
                Value container = sp[-3];
                Value index = sp[-2];
                Value value = sp[-1];
                if (!is_int(index)) {
                    vm_error(vm, in.line, "index must be an int");
                    vm->sp = sp;
                    return false;
                }
                if (!is_object_type(container, OBJ_ARRAY)) {
                    vm_errorf(vm, in.line, "cannot assign into %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return false;
                }
                ObjArray *array = (ObjArray *)container.as.obj;
                int64_t position = index.as.integer;
                if (position < 0 || position >= array->count) {
                    vm_error(vm, in.line, "index out of bounds");
                    vm->sp = sp;
                    return false;
                }
                array->values[position] = value;
                sp -= 2;
                DISPATCH();
            }
            op_print: {
                NEED(1);
                Value value = *--sp;
                value_print(stdout, value);
                fputc('\n', stdout);
                DISPATCH();
            }
            op_add_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = INT_VAL((int64_t)((uint64_t)value.as.integer +
                                               (uint64_t)(int64_t)in.c));
                } else if (value.type == VAL_FLOAT) {
                    result = FLOAT_VAL(value.as.number + (double)in.c);
                } else if (!arithmetic_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_ADD, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_sub_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = INT_VAL((int64_t)((uint64_t)value.as.integer -
                                               (uint64_t)(int64_t)in.c));
                } else if (value.type == VAL_FLOAT) {
                    result = FLOAT_VAL(value.as.number - (double)in.c);
                } else if (!arithmetic_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_SUB, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_mul_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = INT_VAL((int64_t)((uint64_t)value.as.integer *
                                               (uint64_t)(int64_t)in.c));
                } else if (value.type == VAL_FLOAT) {
                    result = FLOAT_VAL(value.as.number * (double)in.c);
                } else if (!arithmetic_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_MUL, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_add_local_imm_store: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = INT_VAL((int64_t)((uint64_t)value.as.integer +
                                               (uint64_t)(int64_t)in.c));
                } else if (value.type == VAL_FLOAT) {
                    result = FLOAT_VAL(value.as.number + (double)in.c);
                } else if (!arithmetic_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_ADD, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.a] = result;
                DISPATCH();
            }
            op_sub_local_imm_store: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = INT_VAL((int64_t)((uint64_t)value.as.integer -
                                               (uint64_t)(int64_t)in.c));
                } else if (value.type == VAL_FLOAT) {
                    result = FLOAT_VAL(value.as.number - (double)in.c);
                } else if (!arithmetic_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_SUB, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.a] = result;
                DISPATCH();
            }
            op_lt_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = BOOL_VAL(value.as.integer < (int64_t)in.c);
                } else if (value.type == VAL_FLOAT) {
                    result = BOOL_VAL(value.as.number < (double)in.c);
                } else if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_LT, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_le_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = BOOL_VAL(value.as.integer <= (int64_t)in.c);
                } else if (value.type == VAL_FLOAT) {
                    result = BOOL_VAL(value.as.number <= (double)in.c);
                } else if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_LE, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_gt_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = BOOL_VAL(value.as.integer > (int64_t)in.c);
                } else if (value.type == VAL_FLOAT) {
                    result = BOOL_VAL(value.as.number > (double)in.c);
                } else if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_GT, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_ge_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = BOOL_VAL(value.as.integer >= (int64_t)in.c);
                } else if (value.type == VAL_FLOAT) {
                    result = BOOL_VAL(value.as.number >= (double)in.c);
                } else if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                              OP_GE, &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_eq_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = BOOL_VAL(value.as.integer == (int64_t)in.c);
                } else if (value.type == VAL_FLOAT) {
                    result = BOOL_VAL(value.as.number == (double)in.c);
                } else {
                    result = BOOL_VAL(values_equal(
                        value, INT_VAL((int64_t)in.c)));
                }
                PUSH(result);
                DISPATCH();
            }
            op_ne_local_imm: {
                Value value = frame->locals[in.a];
                Value result;
                if (is_int(value)) {
                    result = BOOL_VAL(value.as.integer != (int64_t)in.c);
                } else if (value.type == VAL_FLOAT) {
                    result = BOOL_VAL(value.as.number != (double)in.c);
                } else {
                    result = BOOL_VAL(!values_equal(
                        value, INT_VAL((int64_t)in.c)));
                }
                PUSH(result);
                DISPATCH();
            }
            op_add_locals: {
                Value a = frame->locals[in.a];
                Value b = frame->locals[in.b];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) + as_double(b));
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
                } else if (!arithmetic_result(vm, a, b, OP_ADD, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_sub_locals: {
                Value a = frame->locals[in.a];
                Value b = frame->locals[in.b];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) - as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_SUB, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_mul_locals: {
                Value a = frame->locals[in.a];
                Value b = frame->locals[in.b];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) * as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_MUL, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_add_global_local: {
                Value a = vm->globals[in.c];
                Value b = frame->locals[in.a];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) + as_double(b));
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
                } else if (!arithmetic_result(vm, a, b, OP_ADD, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                vm->globals[in.c] = result;
                DISPATCH();
            }
            op_add_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) + as_double(b));
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
                } else if (!arithmetic_result(vm, a, b, OP_ADD, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_sub_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) - as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_SUB, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_mul_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) * as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_MUL, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_lt_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = BOOL_VAL(a.as.integer < b.as.integer);
                } else if (is_number(a) && is_number(b)) {
                    result = BOOL_VAL(as_double(a) < as_double(b));
                } else if (!comparison_result(vm, a, b, OP_LT, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_le_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = BOOL_VAL(a.as.integer <= b.as.integer);
                } else if (is_number(a) && is_number(b)) {
                    result = BOOL_VAL(as_double(a) <= as_double(b));
                } else if (!comparison_result(vm, a, b, OP_LE, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_gt_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = BOOL_VAL(a.as.integer > b.as.integer);
                } else if (is_number(a) && is_number(b)) {
                    result = BOOL_VAL(as_double(a) > as_double(b));
                } else if (!comparison_result(vm, a, b, OP_GT, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_ge_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = BOOL_VAL(a.as.integer >= b.as.integer);
                } else if (is_number(a) && is_number(b)) {
                    result = BOOL_VAL(as_double(a) >= as_double(b));
                } else if (!comparison_result(vm, a, b, OP_GE, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_eq_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = BOOL_VAL(a.as.integer == b.as.integer);
                } else if (a.type == VAL_FLOAT && b.type == VAL_FLOAT) {
                    result = BOOL_VAL(a.as.number == b.as.number);
                } else {
                    result = BOOL_VAL(values_equal(a, b));
                }
                sp[-1] = result;
                DISPATCH();
            }
            op_ne_const: {
                NEED(1);
                Value a = sp[-1];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = BOOL_VAL(a.as.integer != b.as.integer);
                } else if (a.type == VAL_FLOAT && b.type == VAL_FLOAT) {
                    result = BOOL_VAL(a.as.number != b.as.number);
                } else {
                    result = BOOL_VAL(!values_equal(a, b));
                }
                sp[-1] = result;
                DISPATCH();
            }

            op_add_locals_store: {
                Value a = frame->locals[in.a];
                Value b = frame->locals[in.b];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) + as_double(b));
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
                } else if (!arithmetic_result(vm, a, b, OP_ADD, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.c] = result;
                DISPATCH();
            }
            op_sub_locals_store: {
                Value a = frame->locals[in.a];
                Value b = frame->locals[in.b];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) - as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_SUB, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.c] = result;
                DISPATCH();
            }
            op_mul_locals_store: {
                Value a = frame->locals[in.a];
                Value b = frame->locals[in.b];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) * as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_MUL, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.c] = result;
                DISPATCH();
            }
            op_add_to_local: {
                NEED(1);
                Value value = sp[-1];
                Value local = frame->locals[in.a];
                Value result;
                if (is_int(value) && is_int(local)) {
                    result = INT_VAL((int64_t)((uint64_t)value.as.integer +
                                               (uint64_t)local.as.integer));
                } else if (is_number(value) && is_number(local)) {
                    result = FLOAT_VAL(as_double(value) + as_double(local));
                } else if (is_object_type(value, OBJ_STRING) &&
                           is_object_type(local, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)value.as.obj, (ObjString *)local.as.obj));
                } else if (!arithmetic_result(vm, value, local, OP_ADD, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                sp--;
                frame->locals[in.a] = result;
                DISPATCH();
            }
            op_add_local_const: {
                Value a = frame->locals[in.a];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) + as_double(b));
                } else if (is_object_type(a, OBJ_STRING) &&
                           is_object_type(b, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj));
                } else if (!arithmetic_result(vm, a, b, OP_ADD, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_sub_local_const: {
                Value a = frame->locals[in.a];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) - as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_SUB, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_mul_local_const: {
                Value a = frame->locals[in.a];
                Value b = frame->function->constants[in.c];
                Value result;
                if (is_int(a) && is_int(b)) {
                    result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                               (uint64_t)b.as.integer));
                } else if (is_number(a) && is_number(b)) {
                    result = FLOAT_VAL(as_double(a) * as_double(b));
                } else if (!arithmetic_result(vm, a, b, OP_MUL, &result,
                                              in.line)) {
                    vm->sp = sp;
                    return false;
                }
                PUSH(result);
                DISPATCH();
            }
            op_mul_add_to_local: {
                Value x = frame->locals[in.b];
                int y_index = (int)((uint32_t)in.c & 0xFFFFu);
                int multiply_line = (int)((uint32_t)in.c >> 16);
                Value y = frame->locals[y_index];
                Value product;
                if (is_int(x) && is_int(y)) {
                    product = INT_VAL((int64_t)((uint64_t)x.as.integer *
                                                (uint64_t)y.as.integer));
                } else if (is_number(x) && is_number(y)) {
                    product = FLOAT_VAL(as_double(x) * as_double(y));
                } else if (!arithmetic_result(vm, x, y, OP_MUL, &product,
                                              multiply_line)) {
                    vm->sp = sp;
                    return false;
                }
                Value destination = frame->locals[in.a];
                Value result;
                if (is_int(product) && is_int(destination)) {
                    result = INT_VAL((int64_t)((uint64_t)product.as.integer +
                                               (uint64_t)destination.as.integer));
                } else if (is_number(product) && is_number(destination)) {
                    result = FLOAT_VAL(as_double(product) +
                                       as_double(destination));
                } else if (!arithmetic_result(vm, product, destination, OP_ADD,
                                              &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.a] = result;
                DISPATCH();
            }
            op_index_add_to_local: {
                int index_local = (int)((uint32_t)in.c & 0xFFFFu);
                int index_line = (int)((uint32_t)in.c >> 16);
                Value container = frame->locals[in.b];
                Value index_value = frame->locals[index_local];
                if (!is_int(index_value)) {
                    vm_error(vm, index_line, "index must be an int");
                    vm->sp = sp;
                    return false;
                }
                if (!is_object_type(container, OBJ_ARRAY)) {
                    vm_errorf(vm, index_line, "cannot index %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return false;
                }
                ObjArray *array = (ObjArray *)container.as.obj;
                int64_t position = index_value.as.integer;
                if (position < 0 || position >= array->count) {
                    vm_error(vm, index_line, "index out of bounds");
                    vm->sp = sp;
                    return false;
                }
                Value element = array->values[position];
                Value destination = frame->locals[in.a];
                Value result;
                if (is_int(destination) && is_int(element)) {
                    result = INT_VAL((int64_t)((uint64_t)destination.as.integer +
                                               (uint64_t)element.as.integer));
                } else if (is_number(destination) && is_number(element)) {
                    result = FLOAT_VAL(as_double(destination) +
                                       as_double(element));
                } else if (is_object_type(destination, OBJ_STRING) &&
                           is_object_type(element, OBJ_STRING)) {
                    result = OBJ_VAL(concat_strings(
                        vm, (ObjString *)destination.as.obj,
                        (ObjString *)element.as.obj));
                } else if (!arithmetic_result(vm, destination, element, OP_ADD,
                                              &result, in.line)) {
                    vm->sp = sp;
                    return false;
                }
                frame->locals[in.a] = result;
                DISPATCH();
            }
            op_jlt_local_imm: {
                Value value = frame->locals[in.a];
                bool take;
                if (is_int(value)) {
                    take = value.as.integer < (int64_t)in.c;
                } else if (value.type == VAL_FLOAT) {
                    take = value.as.number < (double)in.c;
                } else {
                    Value result;
                    if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                           OP_LT, &result, in.line)) {
                        vm->sp = sp;
                        return false;
                    }
                    take = result.as.boolean;
                }
                if (take) ip = frame->function->code + (int)in.b;
                DISPATCH();
            }
            op_jle_local_imm: {
                Value value = frame->locals[in.a];
                bool take;
                if (is_int(value)) {
                    take = value.as.integer <= (int64_t)in.c;
                } else if (value.type == VAL_FLOAT) {
                    take = value.as.number <= (double)in.c;
                } else {
                    Value result;
                    if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                           OP_LE, &result, in.line)) {
                        vm->sp = sp;
                        return false;
                    }
                    take = result.as.boolean;
                }
                if (take) ip = frame->function->code + (int)in.b;
                DISPATCH();
            }
            op_jgt_local_imm: {
                Value value = frame->locals[in.a];
                bool take;
                if (is_int(value)) {
                    take = value.as.integer > (int64_t)in.c;
                } else if (value.type == VAL_FLOAT) {
                    take = value.as.number > (double)in.c;
                } else {
                    Value result;
                    if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                           OP_GT, &result, in.line)) {
                        vm->sp = sp;
                        return false;
                    }
                    take = result.as.boolean;
                }
                if (take) ip = frame->function->code + (int)in.b;
                DISPATCH();
            }
            op_jge_local_imm: {
                Value value = frame->locals[in.a];
                bool take;
                if (is_int(value)) {
                    take = value.as.integer >= (int64_t)in.c;
                } else if (value.type == VAL_FLOAT) {
                    take = value.as.number >= (double)in.c;
                } else {
                    Value result;
                    if (!comparison_result(vm, value, INT_VAL((int64_t)in.c),
                                           OP_GE, &result, in.line)) {
                        vm->sp = sp;
                        return false;
                    }
                    take = result.as.boolean;
                }
                if (take) ip = frame->function->code + (int)in.b;
                DISPATCH();
            }
            op_jeq_local_imm: {
                Value value = frame->locals[in.a];
                bool take;
                if (is_int(value)) {
                    take = value.as.integer == (int64_t)in.c;
                } else if (value.type == VAL_FLOAT) {
                    take = value.as.number == (double)in.c;
                } else {
                    take = values_equal(value, INT_VAL((int64_t)in.c));
                }
                if (take) ip = frame->function->code + (int)in.b;
                DISPATCH();
            }
            op_jne_local_imm: {
                Value value = frame->locals[in.a];
                bool take;
                if (is_int(value)) {
                    take = value.as.integer != (int64_t)in.c;
                } else if (value.type == VAL_FLOAT) {
                    take = value.as.number != (double)in.c;
                } else {
                    take = !values_equal(value, INT_VAL((int64_t)in.c));
                }
                if (take) ip = frame->function->code + (int)in.b;
                DISPATCH();
            }
            op_abort: {
                vm_error(vm, 0, "execution ran past end of function");
                vm->sp = sp;
                return false;
            }

    }

#undef PUSH
#undef NEED
#undef DISPATCH
}
