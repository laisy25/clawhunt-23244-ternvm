/* Heap objects and the mark-and-sweep collector. */
#include "tern.h"

#include <stdlib.h>
#include <string.h>

static Obj *allocate_object(VM *vm, size_t size, ObjType type) {
    if (vm->gc_enabled &&
        (vm->gc_stress || vm->bytes_allocated + size > vm->next_gc)) {
        collect_garbage(vm);
    }
    Obj *object = (Obj *)xmalloc(size);
    object->type = type;
    object->marked = false;
    object->size = size;
    object->next = vm->objects;
    vm->objects = object;
    vm->bytes_allocated += size;
    return object;
}

ObjString *copy_string(VM *vm, const char *chars, int length) {
    ObjString *string =
        (ObjString *)allocate_object(vm, sizeof(ObjString), OBJ_STRING);
    string->length = length;
    string->hash = hash_string(chars, length);
    string->chars = (char *)xmalloc((size_t)length + 1);
    memcpy(string->chars, chars, (size_t)length);
    string->chars[length] = '\0';
    string->obj.size += (size_t)length + 1;
    vm->bytes_allocated += (size_t)length + 1;
    return string;
}

ObjString *concat_strings(VM *vm, ObjString *a, ObjString *b) {
    int length = a->length + b->length;
    char *chars = (char *)xmalloc((size_t)length + 1);
    memcpy(chars, a->chars, (size_t)a->length);
    memcpy(chars + a->length, b->chars, (size_t)b->length);
    chars[length] = '\0';
    /* The caller keeps a and b reachable while copy_string may collect. */
    ObjString *result = copy_string(vm, chars, length);
    free(chars);
    return result;
}

ObjArray *new_array(VM *vm) {
    ObjArray *array =
        (ObjArray *)allocate_object(vm, sizeof(ObjArray), OBJ_ARRAY);
    array->count = 0;
    array->capacity = 0;
    array->values = NULL;
    return array;
}

void array_append(VM *vm, ObjArray *array, Value value) {
    if (array->count == array->capacity) {
        int capacity = array->capacity < 8 ? 8 : array->capacity * 2;
        size_t old_bytes = (size_t)array->capacity * sizeof(Value);
        size_t new_bytes = (size_t)capacity * sizeof(Value);
        array->values = (Value *)xrealloc(array->values, new_bytes);
        array->capacity = capacity;
        array->obj.size += new_bytes - old_bytes;
        vm->bytes_allocated += new_bytes - old_bytes;
    }
    array->values[array->count++] = value;
}

ObjString *string_char_at(VM *vm, ObjString *string, int index) {
    /* The caller keeps the source string reachable while copy_string may run. */
    return copy_string(vm, string->chars + index, 1);
}

void mark_object(VM *vm, Obj *object) {
    if (object == NULL || object->marked) return;
    object->marked = true;
    if (vm->gray_count + 1 > vm->gray_capacity) {
        int capacity = vm->gray_capacity < 256 ? 256 : vm->gray_capacity * 2;
        vm->gray_stack = (Obj **)xrealloc(
            vm->gray_stack, (size_t)capacity * sizeof(Obj *));
        vm->gray_capacity = capacity;
    }
    vm->gray_stack[vm->gray_count++] = object;
}

void mark_value(VM *vm, Value value) {
    if (IS_OBJ(value)) mark_object(vm, value.as.obj);
}

static void blacken(VM *vm, Obj *object) {
    if (object->type == OBJ_ARRAY) {
        ObjArray *array = (ObjArray *)object;
        for (int i = 0; i < array->count; i++) {
            mark_value(vm, array->values[i]);
        }
    }
}

static void free_object(Obj *object) {
    if (object->type == OBJ_STRING) {
        ObjString *string = (ObjString *)object;
        free(string->chars);
    } else if (object->type == OBJ_ARRAY) {
        ObjArray *array = (ObjArray *)object;
        free(array->values);
    }
    free(object);
}

void collect_garbage(VM *vm) {
    vm->gray_count = 0;

    for (int i = 0; i < vm->function_count; i++) {
        Function *function = vm->functions[i];
        for (int j = 0; j < function->const_count; j++) {
            mark_value(vm, function->constants[j]);
        }
    }

    for (int i = 0; i < vm->frame_count; i++) {
        CallFrame *frame = &vm->frames[i];
        for (int j = 0; j < frame->function->nlocals; j++) {
            mark_value(vm, frame->locals[j]);
        }
    }

    for (Value *slot = vm->stack; slot < vm->sp; slot++) {
        mark_value(vm, *slot);
    }

    for (int i = 0; i < vm->global_count; i++) {
        mark_value(vm, vm->globals[i]);
    }

    while (vm->gray_count > 0) {
        Obj *object = vm->gray_stack[--vm->gray_count];
        blacken(vm, object);
    }

    Obj **link = &vm->objects;
    while (*link != NULL) {
        Obj *object = *link;
        if (object->marked) {
            object->marked = false;
            link = &object->next;
        } else {
            *link = object->next;
            vm->bytes_allocated -= object->size;
            free_object(object);
        }
    }

    if (vm->bytes_allocated < 64 * 1024) {
        vm->next_gc = 64 * 1024;
    } else {
        vm->next_gc = vm->bytes_allocated * 2;
    }
}

void free_all_objects(VM *vm) {
    Obj *object = vm->objects;
    while (object != NULL) {
        Obj *next = object->next;
        free_object(object);
        object = next;
    }
    vm->objects = NULL;
    free(vm->gray_stack);
    vm->gray_stack = NULL;
    vm->gray_count = 0;
    vm->gray_capacity = 0;
}
