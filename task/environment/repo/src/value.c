/* Value helpers: allocation wrappers, equality, hashing, and printing. */
#include "tern.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

void *xmalloc(size_t size) {
    void *ptr = malloc(size ? size : 1);
    if (ptr == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(70);
    }
    return ptr;
}

void *xcalloc(size_t count, size_t size) {
    void *ptr = calloc(count ? count : 1, size ? size : 1);
    if (ptr == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(70);
    }
    return ptr;
}

void *xrealloc(void *ptr, size_t size) {
    void *next = realloc(ptr, size ? size : 1);
    if (next == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(70);
    }
    return next;
}

const char *value_type_name(Value value) {
    switch (value.type) {
        case VAL_NIL: return "nil";
        case VAL_BOOL: return "bool";
        case VAL_INT: return "int";
        case VAL_FLOAT: return "float";
        case VAL_OBJ:
            if (value.as.obj->type == OBJ_STRING) return "string";
            if (value.as.obj->type == OBJ_ARRAY) return "array";
            return "object";
    }
    return "unknown";
}

bool value_is_falsey(Value value) {
    if (IS_NIL(value)) return true;
    if (IS_BOOL(value)) return !value.as.boolean;
    return false;
}

static bool numbers_equal(Value a, Value b) {
    if (IS_INT(a) && IS_INT(b)) return a.as.integer == b.as.integer;
    double x = IS_INT(a) ? (double)a.as.integer : a.as.number;
    double y = IS_INT(b) ? (double)b.as.integer : b.as.number;
    return x == y;
}

bool values_equal(Value a, Value b) {
    if (IS_NUMBER(a) && IS_NUMBER(b)) return numbers_equal(a, b);
    if (a.type != b.type) return false;
    switch (a.type) {
        case VAL_NIL: return true;
        case VAL_BOOL: return a.as.boolean == b.as.boolean;
        case VAL_INT: return a.as.integer == b.as.integer;
        case VAL_FLOAT: return a.as.number == b.as.number;
        case VAL_OBJ: {
            Obj *left = a.as.obj;
            Obj *right = b.as.obj;
            if (left == right) return true;
            if (left->type != right->type) return false;
            if (left->type == OBJ_STRING) {
                ObjString *ls = (ObjString *)left;
                ObjString *rs = (ObjString *)right;
                return ls->length == rs->length &&
                       memcmp(ls->chars, rs->chars, (size_t)ls->length) == 0;
            }
            return false;
        }
    }
    return false;
}

void value_print(FILE *out, Value value) {
    switch (value.type) {
        case VAL_NIL: fputs("nil", out); break;
        case VAL_BOOL: fputs(value.as.boolean ? "true" : "false", out); break;
        case VAL_INT: fprintf(out, "%" PRId64, value.as.integer); break;
        case VAL_FLOAT: fprintf(out, "%.17g", value.as.number); break;
        case VAL_OBJ:
            if (value.as.obj->type == OBJ_STRING) {
                ObjString *string = (ObjString *)value.as.obj;
                fwrite(string->chars, 1, (size_t)string->length, out);
            } else if (value.as.obj->type == OBJ_ARRAY) {
                ObjArray *array = (ObjArray *)value.as.obj;
                fprintf(out, "[array:len=%d]", array->count);
            } else {
                fputs("<object>", out);
            }
            break;
    }
}

uint32_t hash_string(const char *chars, int length) {
    uint32_t hash = 2166136261u;
    for (int i = 0; i < length; i++) {
        hash ^= (uint8_t)chars[i];
        hash *= 16777619u;
    }
    return hash;
}
