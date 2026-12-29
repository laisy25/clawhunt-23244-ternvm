/* Assembly-like text loader for TernVM programs. */
#include "tern.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char **names;
    int count;
    int capacity;
} NameTable;

typedef struct {
    char *name;
    int index;
} Label;

typedef enum {
    SYM_NONE,
    SYM_LABEL,
    SYM_FUNCTION,
    SYM_GLOBAL
} SymKind;

typedef struct {
    char *name;
    SymKind kind;
} PendingSym;

typedef struct {
    Function *function;
    PendingSym *pending;
    int pending_count;
    int pending_capacity;
    Label *labels;
    int label_count;
    int label_capacity;
} ParsedFunction;

typedef struct {
    VM *vm;
    ParsedFunction *functions;
    int function_count;
    int function_capacity;
    NameTable globals;
    char *error;
    size_t error_size;
    bool failed;
    bool open;
} Loader;

static void set_error(Loader *loader, int line, const char *format, ...) {
    if (loader->failed) return;
    loader->failed = true;
    char message[384];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (line > 0) {
        snprintf(loader->error, loader->error_size, "line %d: %s", line, message);
    } else {
        snprintf(loader->error, loader->error_size, "%s", message);
    }
}

static char *xstrdup(const char *text) {
    size_t length = strlen(text);
    char *copy = (char *)xmalloc(length + 1);
    memcpy(copy, text, length + 1);
    return copy;
}

static int name_table_get(NameTable *table, const char *name) {
    for (int i = 0; i < table->count; i++) {
        if (strcmp(table->names[i], name) == 0) return i;
    }
    if (table->count + 1 > table->capacity) {
        int capacity = table->capacity < 8 ? 8 : table->capacity * 2;
        table->names = (char **)xrealloc(
            table->names, (size_t)capacity * sizeof(char *));
        table->capacity = capacity;
    }
    table->names[table->count] = xstrdup(name);
    return table->count++;
}

static Function *find_function(VM *vm, const char *name) {
    for (int i = 0; i < vm->function_count; i++) {
        if (strcmp(vm->functions[i]->name, name) == 0) {
            return vm->functions[i];
        }
    }
    return NULL;
}

static void vm_add_function(VM *vm, Function *function) {
    if (vm->function_count + 1 > vm->function_capacity) {
        int capacity = vm->function_capacity < 8 ? 8 : vm->function_capacity * 2;
        vm->functions = (Function **)xrealloc(
            vm->functions, (size_t)capacity * sizeof(Function *));
        vm->function_capacity = capacity;
    }
    vm->functions[vm->function_count++] = function;
}

static Function *new_function(const char *name, int arity, int nlocals) {
    Function *function = (Function *)xcalloc(1, sizeof(Function));
    function->name = xstrdup(name);
    function->arity = arity;
    function->nlocals = nlocals;
    return function;
}

static void function_add_constant(Function *function, Value value) {
    if (function->const_count + 1 > function->const_capacity) {
        int capacity = function->const_capacity < 8 ? 8 : function->const_capacity * 2;
        function->constants = (Value *)xrealloc(
            function->constants, (size_t)capacity * sizeof(Value));
        function->const_capacity = capacity;
    }
    function->constants[function->const_count++] = value;
}

static void function_add_code(Function *function, Instr instruction) {
    if (function->code_count + 1 > function->code_capacity) {
        int capacity = function->code_capacity < 32 ? 32 : function->code_capacity * 2;
        function->code = (Instr *)xrealloc(
            function->code, (size_t)capacity * sizeof(Instr));
        function->code_capacity = capacity;
    }
    function->code[function->code_count++] = instruction;
}

static char *read_file(const char *path, size_t *length_out, char *error,
                       size_t error_size) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        snprintf(error, error_size, "cannot open %s", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        snprintf(error, error_size, "cannot seek %s", path);
        return NULL;
    }
    long size = ftell(file);
    if (size < 0) {
        fclose(file);
        snprintf(error, error_size, "cannot size %s", path);
        return NULL;
    }
    rewind(file);
    char *buffer = (char *)xmalloc((size_t)size + 1);
    size_t read = fread(buffer, 1, (size_t)size, file);
    fclose(file);
    if (read != (size_t)size) {
        free(buffer);
        snprintf(error, error_size, "cannot read %s", path);
        return NULL;
    }
    buffer[size] = '\0';
    *length_out = (size_t)size;
    return buffer;
}

static void strip_comment(char *line) {
    bool in_string = false;
    for (char *p = line; *p != '\0'; p++) {
        if (*p == '"') {
            if (in_string && p > line && p[-1] == '\\') {
                continue;
            }
            in_string = !in_string;
        } else if (!in_string && (*p == '#' || *p == ';')) {
            *p = '\0';
            return;
        }
    }
}

static char *trim(char *text) {
    while (*text == ' ' || *text == '\t' || *text == '\r') text++;
    size_t length = strlen(text);
    while (length > 0) {
        char last = text[length - 1];
        if (last != ' ' && last != '\t' && last != '\r') break;
        text[--length] = '\0';
    }
    return text;
}

static bool is_ident_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static bool is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static bool is_identifier(const char *text) {
    if (!is_ident_start(*text)) return false;
    for (const char *p = text + 1; *p != '\0'; p++) {
        if (!is_ident_char(*p)) return false;
    }
    return true;
}

static bool next_token(char **cursor, char *out, size_t capacity,
                       bool allow_string, bool *was_string) {
    char *p = *cursor;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') return false;
    if (was_string != NULL) *was_string = false;
    if (*p == '"') {
        if (!allow_string) return false;
        if (was_string != NULL) *was_string = true;
        p++;
        size_t length = 0;
        while (*p != '\0' && *p != '"') {
            unsigned char value = (unsigned char)*p++;
            if (value == '\\') {
                char escape = *p++;
                switch (escape) {
                    case 'n': value = '\n'; break;
                    case 't': value = '\t'; break;
                    case 'r': value = '\r'; break;
                    case '\\': value = '\\'; break;
                    case '"': value = '"'; break;
                    case '0': value = '\0'; break;
                    case 'x': {
                        if (!isxdigit((unsigned char)p[0]) ||
                            !isxdigit((unsigned char)p[1])) {
                            return false;
                        }
                        char hex[3] = {p[0], p[1], '\0'};
                        value = (unsigned char)strtoul(hex, NULL, 16);
                        p += 2;
                        break;
                    }
                    default:
                        return false;
                }
            }
            if (length + 1 >= capacity) return false;
            out[length++] = (char)value;
        }
        if (*p != '"') return false;
        p++;
        out[length] = '\0';
        *cursor = p;
        return true;
    }
    size_t length = 0;
    while (*p != '\0' && !isspace((unsigned char)*p)) {
        if (length + 1 >= capacity) return false;
        out[length++] = *p++;
    }
    out[length] = '\0';
    *cursor = p;
    return true;
}

static bool expect_end(char *cursor, const char *what) {
    (void)what;
    while (*cursor == ' ' || *cursor == '\t') cursor++;
    return *cursor == '\0';
}

static bool parse_long(const char *text, long *value) {
    errno = 0;
    char *end = NULL;
    long parsed = strtol(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0') return false;
    *value = parsed;
    return true;
}

static bool parse_i64(const char *text, int64_t *value) {
    errno = 0;
    char *end = NULL;
    long long parsed = strtoll(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0') return false;
    *value = (int64_t)parsed;
    return true;
}

static bool parse_double(const char *text, double *value) {
    errno = 0;
    char *end = NULL;
    double parsed = strtod(text, &end);
    if (end == text || *end != '\0') return false;
    *value = parsed;
    return true;
}

static ParsedFunction *current_function(Loader *loader) {
    if (!loader->open || loader->function_count == 0) return NULL;
    return &loader->functions[loader->function_count - 1];
}

static void add_label(Loader *loader, ParsedFunction *parsed, const char *name,
                      int line) {
    for (int i = 0; i < parsed->label_count; i++) {
        if (strcmp(parsed->labels[i].name, name) == 0) {
            set_error(loader, line, "duplicate label '%s'", name);
            return;
        }
    }
    if (parsed->label_count + 1 > parsed->label_capacity) {
        int capacity = parsed->label_capacity < 8 ? 8 : parsed->label_capacity * 2;
        parsed->labels = (Label *)xrealloc(
            parsed->labels, (size_t)capacity * sizeof(Label));
        parsed->label_capacity = capacity;
    }
    parsed->labels[parsed->label_count].name = xstrdup(name);
    parsed->labels[parsed->label_count].index = parsed->function->code_count;
    parsed->label_count++;
}

static void add_pending(Loader *loader, ParsedFunction *parsed, const char *name,
                        SymKind kind) {
    (void)loader;
    if (parsed->pending_count + 1 > parsed->pending_capacity) {
        int capacity = parsed->pending_capacity < 16 ? 16 : parsed->pending_capacity * 2;
        parsed->pending = (PendingSym *)xrealloc(
            parsed->pending, (size_t)capacity * sizeof(PendingSym));
        parsed->pending_capacity = capacity;
    }
    parsed->pending[parsed->pending_count].name =
        name != NULL ? xstrdup(name) : NULL;
    parsed->pending[parsed->pending_count].kind = kind;
    parsed->pending_count++;
}

static void append_instruction(Loader *loader, ParsedFunction *parsed,
                               Instr instruction, const char *symbol,
                               SymKind kind) {
    function_add_code(parsed->function, instruction);
    add_pending(loader, parsed, symbol, kind);
}

static void parse_line(Loader *loader, char *line_text, int line_number) {
    char *line = trim(line_text);
    if (*line == '\0') return;

    /* A label occupies a whole line: `name:`. */
    if (is_ident_start(*line)) {
        char *p = line;
        while (is_ident_char(*p)) p++;
        char *after = p;
        while (*after == ' ' || *after == '\t') after++;
        if (*after == ':') {
            ParsedFunction *parsed = current_function(loader);
            if (parsed == NULL) {
                set_error(loader, line_number,
                          "label outside of a function");
                return;
            }
            *p = '\0';
            after++;
            while (*after == ' ' || *after == '\t') after++;
            if (*after != '\0') {
                set_error(loader, line_number,
                          "label must be on its own line");
                return;
            }
            add_label(loader, parsed, line, line_number);
            return;
        }
    }

    char opcode[64];
    char *cursor = line;
    if (!next_token(&cursor, opcode, sizeof(opcode), false, NULL)) {
        set_error(loader, line_number, "expected an instruction");
        return;
    }

    if (strcmp(opcode, ".func") == 0) {
        if (loader->open) {
            set_error(loader, line_number,
                      "nested .func before .end");
            return;
        }
        char name[64];
        char arity_text[32];
        char locals_text[32];
        if (!next_token(&cursor, name, sizeof(name), false, NULL) ||
            !next_token(&cursor, arity_text, sizeof(arity_text), false, NULL) ||
            !next_token(&cursor, locals_text, sizeof(locals_text), false, NULL)) {
            set_error(loader, line_number,
                      ".func requires a name, arity and local count");
            return;
        }
        if (!expect_end(cursor, ".func")) {
            set_error(loader, line_number, "unexpected text after .func");
            return;
        }
        if (!is_identifier(name)) {
            set_error(loader, line_number, "invalid function name '%s'", name);
            return;
        }
        long arity = 0;
        long nlocals = 0;
        if (!parse_long(arity_text, &arity) ||
            !parse_long(locals_text, &nlocals) ||
            arity < 0 || nlocals < 0 || arity > 65535 || nlocals > 65535 ||
            arity > nlocals) {
            set_error(loader, line_number, "invalid arity or local count");
            return;
        }
        if (find_function(loader->vm, name) != NULL) {
            set_error(loader, line_number, "duplicate function '%s'", name);
            return;
        }
        Function *function = new_function(name, (int)arity, (int)nlocals);
        vm_add_function(loader->vm, function);
        if (loader->function_count + 1 > loader->function_capacity) {
            int capacity = loader->function_capacity < 8
                               ? 8
                               : loader->function_capacity * 2;
            loader->functions = (ParsedFunction *)xrealloc(
                loader->functions, (size_t)capacity * sizeof(ParsedFunction));
            loader->function_capacity = capacity;
        }
        ParsedFunction *parsed = &loader->functions[loader->function_count++];
        memset(parsed, 0, sizeof(*parsed));
        parsed->function = function;
        loader->open = true;
        return;
    }

    if (strcmp(opcode, ".end") == 0) {
        if (!expect_end(cursor, ".end")) {
            set_error(loader, line_number, "unexpected text after .end");
            return;
        }
        if (!loader->open) {
            set_error(loader, line_number, ".end outside of a function");
            return;
        }
        loader->open = false;
        return;
    }

    ParsedFunction *parsed = current_function(loader);
    if (parsed == NULL) {
        set_error(loader, line_number,
                  "instruction outside of a function");
        return;
    }

    Instr instruction;
    memset(&instruction, 0, sizeof(instruction));
    instruction.line = line_number;

    bool no_operand = false;
    bool is_binary = false;
    if (strcmp(opcode, "NOP") == 0) { instruction.op = OP_NOP; no_operand = true; }
    else if (strcmp(opcode, "CONST_NIL") == 0) { instruction.op = OP_CONST_NIL; no_operand = true; }
    else if (strcmp(opcode, "CONST_TRUE") == 0) { instruction.op = OP_CONST_TRUE; no_operand = true; }
    else if (strcmp(opcode, "CONST_FALSE") == 0) { instruction.op = OP_CONST_FALSE; no_operand = true; }
    else if (strcmp(opcode, "POP") == 0) { instruction.op = OP_POP; no_operand = true; }
    else if (strcmp(opcode, "DUP") == 0) { instruction.op = OP_DUP; no_operand = true; }
    else if (strcmp(opcode, "SWAP") == 0) { instruction.op = OP_SWAP; no_operand = true; }
    else if (strcmp(opcode, "ADD") == 0) { instruction.op = OP_ADD; is_binary = true; }
    else if (strcmp(opcode, "SUB") == 0) { instruction.op = OP_SUB; is_binary = true; }
    else if (strcmp(opcode, "MUL") == 0) { instruction.op = OP_MUL; is_binary = true; }
    else if (strcmp(opcode, "DIV") == 0) { instruction.op = OP_DIV; is_binary = true; }
    else if (strcmp(opcode, "MOD") == 0) { instruction.op = OP_MOD; is_binary = true; }
    else if (strcmp(opcode, "NEG") == 0) { instruction.op = OP_NEG; no_operand = true; }
    else if (strcmp(opcode, "NOT") == 0) { instruction.op = OP_NOT; no_operand = true; }
    else if (strcmp(opcode, "EQ") == 0) { instruction.op = OP_EQ; is_binary = true; }
    else if (strcmp(opcode, "NE") == 0) { instruction.op = OP_NE; is_binary = true; }
    else if (strcmp(opcode, "LT") == 0) { instruction.op = OP_LT; is_binary = true; }
    else if (strcmp(opcode, "LE") == 0) { instruction.op = OP_LE; is_binary = true; }
    else if (strcmp(opcode, "GT") == 0) { instruction.op = OP_GT; is_binary = true; }
    else if (strcmp(opcode, "GE") == 0) { instruction.op = OP_GE; is_binary = true; }
    else if (strcmp(opcode, "RET") == 0) { instruction.op = OP_RET; no_operand = true; }
    else if (strcmp(opcode, "HALT") == 0) { instruction.op = OP_HALT; no_operand = true; }
    else if (strcmp(opcode, "LEN") == 0) { instruction.op = OP_LEN; no_operand = true; }
    else if (strcmp(opcode, "NEW_ARRAY") == 0) { instruction.op = OP_NEW_ARRAY; no_operand = true; }
    else if (strcmp(opcode, "APPEND") == 0) { instruction.op = OP_APPEND; no_operand = true; }
    else if (strcmp(opcode, "GET_INDEX") == 0) { instruction.op = OP_GET_INDEX; no_operand = true; }
    else if (strcmp(opcode, "SET_INDEX") == 0) { instruction.op = OP_SET_INDEX; no_operand = true; }
    else if (strcmp(opcode, "PRINT") == 0) { instruction.op = OP_PRINT; no_operand = true; }
    else {
        /* Operand-bearing instructions are parsed below. */
        if (strcmp(opcode, "CONST_INT") != 0 &&
            strcmp(opcode, "CONST_FLOAT") != 0 &&
            strcmp(opcode, "CONST_STRING") != 0 &&
            strcmp(opcode, "LOAD") != 0 && strcmp(opcode, "STORE") != 0 &&
            strcmp(opcode, "GET_GLOBAL") != 0 &&
            strcmp(opcode, "SET_GLOBAL") != 0 &&
            strcmp(opcode, "JMP") != 0 && strcmp(opcode, "JZ") != 0 &&
            strcmp(opcode, "JNZ") != 0 && strcmp(opcode, "CALL") != 0) {
            set_error(loader, line_number, "unknown opcode '%s'", opcode);
            return;
        }
    }

    if (no_operand || is_binary) {
        if (!expect_end(cursor, opcode)) {
            set_error(loader, line_number, "unexpected operand for %s", opcode);
            return;
        }
        append_instruction(loader, parsed, instruction, NULL, SYM_NONE);
        return;
    }

    char token[256];
    if (strcmp(opcode, "CONST_INT") == 0 ||
        strcmp(opcode, "CONST_FLOAT") == 0) {
        if (!next_token(&cursor, token, sizeof(token), false, NULL) ||
            !expect_end(cursor, opcode)) {
            set_error(loader, line_number, "%s requires one operand", opcode);
            return;
        }
        Value value;
        if (strcmp(opcode, "CONST_INT") == 0) {
            int64_t parsed_value = 0;
            if (!parse_i64(token, &parsed_value)) {
                set_error(loader, line_number, "invalid integer '%s'", token);
                return;
            }
            value = INT_VAL(parsed_value);
            instruction.op = OP_CONST_INT;
        } else {
            double parsed_value = 0;
            if (!parse_double(token, &parsed_value)) {
                set_error(loader, line_number, "invalid float '%s'", token);
                return;
            }
            value = FLOAT_VAL(parsed_value);
            instruction.op = OP_CONST_FLOAT;
        }
        function_add_constant(parsed->function, value);
        instruction.c = parsed->function->const_count - 1;
        append_instruction(loader, parsed, instruction, NULL, SYM_NONE);
        return;
    }

    if (strcmp(opcode, "CONST_STRING") == 0) {
        bool was_string = false;
        if (!next_token(&cursor, token, sizeof(token), true, &was_string) ||
            !was_string || !expect_end(cursor, opcode)) {
            set_error(loader, line_number,
                      "CONST_STRING requires one quoted string");
            return;
        }
        ObjString *string = copy_string(loader->vm, token, (int)strlen(token));
        function_add_constant(parsed->function, OBJ_VAL(string));
        instruction.op = OP_CONST_STRING;
        instruction.c = parsed->function->const_count - 1;
        append_instruction(loader, parsed, instruction, NULL, SYM_NONE);
        return;
    }

    if (strcmp(opcode, "LOAD") == 0 || strcmp(opcode, "STORE") == 0) {
        if (!next_token(&cursor, token, sizeof(token), false, NULL) ||
            !expect_end(cursor, opcode)) {
            set_error(loader, line_number, "%s requires one slot", opcode);
            return;
        }
        long slot = 0;
        if (!parse_long(token, &slot) || slot < 0 ||
            slot >= parsed->function->nlocals) {
            set_error(loader, line_number, "invalid local slot '%s'", token);
            return;
        }
        instruction.op = strcmp(opcode, "LOAD") == 0 ? OP_LOAD : OP_STORE;
        instruction.c = (int32_t)slot;
        append_instruction(loader, parsed, instruction, NULL, SYM_NONE);
        return;
    }

    if (strcmp(opcode, "GET_GLOBAL") == 0 || strcmp(opcode, "SET_GLOBAL") == 0) {
        if (!next_token(&cursor, token, sizeof(token), false, NULL) ||
            !expect_end(cursor, opcode)) {
            set_error(loader, line_number, "%s requires one name", opcode);
            return;
        }
        if (!is_identifier(token)) {
            set_error(loader, line_number, "invalid global name '%s'", token);
            return;
        }
        instruction.op = strcmp(opcode, "GET_GLOBAL") == 0
                             ? OP_GET_GLOBAL
                             : OP_SET_GLOBAL;
        append_instruction(loader, parsed, instruction, token, SYM_GLOBAL);
        return;
    }

    if (strcmp(opcode, "JMP") == 0 || strcmp(opcode, "JZ") == 0 ||
        strcmp(opcode, "JNZ") == 0) {
        if (!next_token(&cursor, token, sizeof(token), false, NULL) ||
            !expect_end(cursor, opcode)) {
            set_error(loader, line_number, "%s requires one label", opcode);
            return;
        }
        if (!is_identifier(token)) {
            set_error(loader, line_number, "invalid label '%s'", token);
            return;
        }
        instruction.op = strcmp(opcode, "JMP") == 0
                             ? OP_JMP
                             : (strcmp(opcode, "JZ") == 0 ? OP_JZ : OP_JNZ);
        append_instruction(loader, parsed, instruction, token, SYM_LABEL);
        return;
    }

    if (strcmp(opcode, "CALL") == 0) {
        char name[64];
        char argc_text[32];
        if (!next_token(&cursor, name, sizeof(name), false, NULL) ||
            !next_token(&cursor, argc_text, sizeof(argc_text), false, NULL) ||
            !expect_end(cursor, opcode)) {
            set_error(loader, line_number, "CALL requires a function and argc");
            return;
        }
        if (!is_identifier(name)) {
            set_error(loader, line_number, "invalid function name '%s'", name);
            return;
        }
        long argc = 0;
        if (!parse_long(argc_text, &argc) || argc < 0 || argc > 65535) {
            set_error(loader, line_number, "invalid argc '%s'", argc_text);
            return;
        }
        instruction.op = OP_CALL;
        instruction.a = (uint16_t)argc;
        append_instruction(loader, parsed, instruction, name, SYM_FUNCTION);
        return;
    }

    set_error(loader, line_number, "unknown opcode '%s'", opcode);
}

static bool resolve_function(Loader *loader, ParsedFunction *parsed) {
    Function *function = parsed->function;
    for (int i = 0; i < function->code_count; i++) {
        PendingSym *pending = &parsed->pending[i];
        if (pending->kind == SYM_NONE) continue;
        if (pending->kind == SYM_LABEL) {
            int target = -1;
            for (int j = 0; j < parsed->label_count; j++) {
                if (strcmp(parsed->labels[j].name, pending->name) == 0) {
                    target = parsed->labels[j].index;
                    break;
                }
            }
            if (target < 0) {
                set_error(loader, function->code[i].line,
                          "undefined label '%s'", pending->name);
                return false;
            }
            function->code[i].c = target;
        } else if (pending->kind == SYM_FUNCTION) {
            int target = -1;
            for (int j = 0; j < loader->vm->function_count; j++) {
                if (strcmp(loader->vm->functions[j]->name, pending->name) == 0) {
                    target = j;
                    break;
                }
            }
            if (target < 0) {
                set_error(loader, function->code[i].line,
                          "undefined function '%s'", pending->name);
                return false;
            }
            if (loader->vm->functions[target]->arity != function->code[i].a) {
                set_error(loader, function->code[i].line,
                          "function '%s' expects %d arguments, got %d",
                          pending->name, loader->vm->functions[target]->arity,
                          function->code[i].a);
                return false;
            }
            function->code[i].c = target;
        } else if (pending->kind == SYM_GLOBAL) {
            function->code[i].c =
                name_table_get(&loader->globals, pending->name);
        }
    }
    return true;
}

Function *load_program(VM *vm, const char *path, char *error,
                       size_t error_size) {
    Loader loader;
    memset(&loader, 0, sizeof(loader));
    loader.vm = vm;
    loader.error = error;
    loader.error_size = error_size;
    if (error_size > 0) error[0] = '\0';

    size_t length = 0;
    char *source = read_file(path, &length, error, error_size);
    if (source == NULL) return NULL;
    (void)length;

    vm->gc_enabled = false;

    int line_number = 0;
    char *cursor = source;
    while (*cursor != '\0' && !loader.failed) {
        line_number++;
        char *line = cursor;
        char *newline = strchr(cursor, '\n');
        if (newline != NULL) {
            *newline = '\0';
            cursor = newline + 1;
        } else {
            cursor += strlen(cursor);
        }
        strip_comment(line);
        parse_line(&loader, line, line_number);
    }
    free(source);

    if (!loader.failed && loader.open) {
        set_error(&loader, 0, "unterminated .func (missing .end)");
    }

    if (!loader.failed) {
        for (int i = 0; i < loader.function_count; i++) {
            if (!resolve_function(&loader, &loader.functions[i])) break;
        }
    }

    Function *main_function = NULL;
    if (!loader.failed) {
        main_function = find_function(vm, "main");
        if (main_function == NULL) {
            set_error(&loader, 0, "program has no main function");
        } else if (main_function->arity != 0) {
            set_error(&loader, 0, "main must take no arguments");
        }
    }

    for (int i = 0; i < loader.globals.count; i++) {
        free(loader.globals.names[i]);
    }
    free(loader.globals.names);
    for (int i = 0; i < loader.function_count; i++) {
        ParsedFunction *parsed = &loader.functions[i];
        for (int j = 0; j < parsed->pending_count; j++) {
            free(parsed->pending[j].name);
        }
        free(parsed->pending);
        for (int j = 0; j < parsed->label_count; j++) {
            free(parsed->labels[j].name);
        }
        free(parsed->labels);
    }
    free(loader.functions);

    if (loader.failed) return NULL;

    vm->global_count = loader.globals.count;
    vm->globals = (Value *)xcalloc((size_t)(vm->global_count > 0
                                                ? vm->global_count
                                                : 1),
                                    sizeof(Value));
    for (int i = 0; i < vm->global_count; i++) vm->globals[i] = NIL_VAL;
    return main_function;
}
