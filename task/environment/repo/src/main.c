/* TernVM command line entry point. */
#include "tern.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: tern <program.tern>\n");
        return 64;
    }
    VM vm;
    vm_init(&vm);
    char error[512];
    Function *entry = load_program(&vm, argv[1], error, sizeof(error));
    if (entry == NULL) {
        fprintf(stderr, "load error: %s\n", error);
        vm_free(&vm);
        return 2;
    }
    bool ok = vm_run(&vm, entry);
    fflush(stdout);
    if (!ok) {
        fprintf(stderr, "%s\n", vm.error[0] != '\0'
                                     ? vm.error
                                     : "runtime error: unknown failure");
        vm_free(&vm);
        return 1;
    }
    vm_free(&vm);
    return 0;
}
