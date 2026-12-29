#include "tern.h"

#include <stdlib.h>
#include <string.h>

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

int tern_step(VM *vm) {
    CallFrame *frame = &vm->frames[vm->frame_count - 1];
    Instr *ip = frame->ip;
    Value *sp = vm->sp;
    if (ip < frame->function->code ||
        ip >= frame->function->code + frame->function->code_count) {
        vm_error(vm, 0, "execution ran past end of function");
        vm->sp = sp;
        return -1;
    }
    Instr in = *ip++;
#define PUSH(value)                                                          \
    do {                                                                     \
        if (sp >= vm->stack + STACK_MAX) {                                   \
            vm_error(vm, in.line, "stack overflow");                         \
            vm->sp = sp;                                                     \
            return -1;                                                    \
        }                                                                    \
        *sp++ = (value);                                                     \
    } while (0)

#define NEED(count)                                                          \
    do {                                                                     \
        if ((size_t)(sp - frame->stack_base) < (size_t)(count)) {            \
            vm_error(vm, in.line, "stack underflow");                        \
            vm->sp = sp;                                                     \
            return -1;                                                    \
        }                                                                    \
    } while (0)

        switch (in.op) {
            case OP_NOP:
                break;
            case OP_CONST_NIL:
                PUSH(NIL_VAL);
                break;
            case OP_CONST_TRUE:
                PUSH(BOOL_VAL(true));
                break;
            case OP_CONST_FALSE:
                PUSH(BOOL_VAL(false));
                break;
            case OP_CONST_INT:
            case OP_CONST_FLOAT:
            case OP_CONST_STRING:
                PUSH(frame->function->constants[in.c]);
                break;
            case OP_POP:
                NEED(1);
                sp--;
                break;
            case OP_DUP: {
                NEED(1);
                Value value = sp[-1];
                PUSH(value);
                break;
            }
            case OP_SWAP: {
                NEED(2);
                Value temporary = sp[-2];
                sp[-2] = sp[-1];
                sp[-1] = temporary;
                break;
            }
            case OP_LOAD:
                PUSH(frame->locals[in.c]);
                break;
            case OP_STORE:
                NEED(1);
                frame->locals[in.c] = *--sp;
                break;
            case OP_GET_GLOBAL:
                PUSH(vm->globals[in.c]);
                break;
            case OP_SET_GLOBAL:
                NEED(1);
                vm->globals[in.c] = *--sp;
                break;
            case OP_ADD: {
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
                    return -1;
                }
                sp -= 2;
                PUSH(result);
                break;
            }
            case OP_SUB:
            case OP_MUL: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                if (!is_number(a) || !is_number(b)) {
                    vm_errorf(vm, in.line, "cannot %s %s and %s",
                              in.op == OP_SUB ? "subtract" : "multiply",
                              value_type_name(a), value_type_name(b));
                    vm->sp = sp;
                    return -1;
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
                break;
            }
            case OP_DIV: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                if (!is_number(a) || !is_number(b)) {
                    vm_errorf(vm, in.line, "cannot divide %s and %s",
                              value_type_name(a), value_type_name(b));
                    vm->sp = sp;
                    return -1;
                }
                Value result;
                if (is_int(a) && is_int(b)) {
                    if (b.as.integer == 0) {
                        vm_error(vm, in.line, "division by zero");
                        vm->sp = sp;
                        return -1;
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
                break;
            }
            case OP_MOD: {
                NEED(2);
                Value a = sp[-2];
                Value b = sp[-1];
                if (!is_int(a) || !is_int(b)) {
                    vm_error(vm, in.line, "modulo requires two ints");
                    vm->sp = sp;
                    return -1;
                }
                if (b.as.integer == 0) {
                    vm_error(vm, in.line, "division by zero");
                    vm->sp = sp;
                    return -1;
                }
                int64_t result_value;
                if (a.as.integer == INT64_MIN && b.as.integer == -1) {
                    result_value = 0;
                } else {
                    result_value = a.as.integer % b.as.integer;
                }
                sp -= 2;
                PUSH(INT_VAL(result_value));
                break;
            }
            case OP_NEG: {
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
                    return -1;
                }
                break;
            }
            case OP_NOT:
                NEED(1);
                sp[-1] = BOOL_VAL(value_is_falsey(sp[-1]));
                break;
            case OP_EQ:
            case OP_NE: {
                NEED(2);
                bool equal = values_equal(sp[-2], sp[-1]);
                if (in.op == OP_NE) equal = !equal;
                sp -= 2;
                PUSH(BOOL_VAL(equal));
                break;
            }
            case OP_LT:
            case OP_LE:
            case OP_GT:
            case OP_GE: {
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
                    return -1;
                }
                sp -= 2;
                PUSH(BOOL_VAL(result));
                break;
            }
            case OP_JMP:
                ip = frame->function->code + in.c;
                break;
            case OP_JZ:
            case OP_JNZ: {
                NEED(1);
                Value condition = *--sp;
                bool jump = in.op == OP_JZ ? value_is_falsey(condition)
                                           : !value_is_falsey(condition);
                if (jump) ip = frame->function->code + in.c;
                break;
            }
            case OP_CALL: {
                Function *callee = vm->functions[in.c];
                int argc = in.a;
                NEED(argc);
                if (vm->frame_count >= FRAMES_MAX) {
                    vm_error(vm, in.line, "call depth exceeded");
                    vm->sp = sp;
                    return -1;
                }
                Value *args = sp - argc;
                frame->ip = ip;
                CallFrame *next = &vm->frames[vm->frame_count++];
                next->function = callee;
                next->ip = callee->code;
                next->locals = (Value *)xmalloc(
                    (size_t)callee->nlocals * sizeof(Value));
                for (int i = 0; i < callee->nlocals; i++) {
                    next->locals[i] = i < argc ? args[i] : NIL_VAL;
                }
                next->stack_base = args;
                sp = args;
                frame = next;
                ip = frame->ip;
                break;
            }
            case OP_RET: {
                if (sp == frame->stack_base) {
                    vm_error(vm, in.line, "return without value");
                    vm->sp = sp;
                    return -1;
                }
                Value result = *--sp;
                Value *base = frame->stack_base;
                free(frame->locals);
                vm->frame_count--;
                if (vm->frame_count == 0) {
                    vm->sp = vm->stack;
                    return 1;
                }
                sp = base;
                *sp++ = result;
                frame = &vm->frames[vm->frame_count - 1];
                ip = frame->ip;
                break;
            }
            case OP_HALT:
                vm->sp = sp;
                return 1;
            case OP_LEN: {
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
                    return -1;
                }
                break;
            }
            case OP_NEW_ARRAY: {
                ObjArray *array = new_array(vm);
                PUSH(OBJ_VAL(array));
                break;
            }
            case OP_APPEND: {
                NEED(2);
                Value container = sp[-2];
                Value value = sp[-1];
                if (!is_object_type(container, OBJ_ARRAY)) {
                    vm_errorf(vm, in.line, "cannot append to %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return -1;
                }
                array_append(vm, (ObjArray *)container.as.obj, value);
                sp--;
                break;
            }
            case OP_GET_INDEX: {
                NEED(2);
                Value container = sp[-2];
                Value index = sp[-1];
                if (!is_int(index)) {
                    vm_error(vm, in.line, "index must be an int");
                    vm->sp = sp;
                    return -1;
                }
                int64_t position = index.as.integer;
                if (is_object_type(container, OBJ_ARRAY)) {
                    ObjArray *array = (ObjArray *)container.as.obj;
                    if (position < 0 || position >= array->count) {
                        vm_error(vm, in.line, "index out of bounds");
                        vm->sp = sp;
                        return -1;
                    }
                    Value result = array->values[position];
                    sp -= 2;
                    PUSH(result);
                } else if (is_object_type(container, OBJ_STRING)) {
                    ObjString *string = (ObjString *)container.as.obj;
                    if (position < 0 || position >= string->length) {
                        vm_error(vm, in.line, "index out of bounds");
                        vm->sp = sp;
                        return -1;
                    }
                    ObjString *result =
                        string_char_at(vm, string, (int)position);
                    sp -= 2;
                    PUSH(OBJ_VAL(result));
                } else {
                    vm_errorf(vm, in.line, "cannot index %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return -1;
                }
                break;
            }
            case OP_SET_INDEX: {
                NEED(3);
                Value container = sp[-3];
                Value index = sp[-2];
                Value value = sp[-1];
                if (!is_int(index)) {
                    vm_error(vm, in.line, "index must be an int");
                    vm->sp = sp;
                    return -1;
                }
                if (!is_object_type(container, OBJ_ARRAY)) {
                    vm_errorf(vm, in.line, "cannot assign into %s",
                              value_type_name(container));
                    vm->sp = sp;
                    return -1;
                }
                ObjArray *array = (ObjArray *)container.as.obj;
                int64_t position = index.as.integer;
                if (position < 0 || position >= array->count) {
                    vm_error(vm, in.line, "index out of bounds");
                    vm->sp = sp;
                    return -1;
                }
                array->values[position] = value;
                sp -= 2;
                break;
            }
            case OP_PRINT: {
                NEED(1);
                Value value = *--sp;
                value_print(stdout, value);
                fputc('\n', stdout);
                break;
            }
            default:
                vm_errorf(vm, in.line, "invalid opcode %u",
                          (unsigned)in.op);
                vm->sp = sp;
                return -1;
        }
    frame->ip = ip;
    vm->sp = sp;
    return 0;
}


#undef PUSH
#undef NEED
