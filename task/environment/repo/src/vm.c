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
    vm->next_gc = 64 * 1024;
}

void vm_free(VM *vm) {
    for (int i = 0; i < vm->frame_count; i++) {
        free(vm->frames[i].locals);
    }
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
    free_all_objects(vm);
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
    frame->locals = (Value *)xmalloc((size_t)entry->nlocals * sizeof(Value));
    for (int i = 0; i < entry->nlocals; i++) frame->locals[i] = NIL_VAL;
    frame->stack_base = vm->sp;

    for (;;) {
        int status = tern_step(vm);
        if (status != 0) return status > 0;
    }
}

