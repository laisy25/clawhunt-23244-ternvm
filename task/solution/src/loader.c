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

static bool is_const_instruction(const Instr *instruction) {
    return instruction->op == OP_CONST_NIL ||
           instruction->op == OP_CONST_TRUE ||
           instruction->op == OP_CONST_FALSE ||
           instruction->op == OP_CONST_INT ||
           instruction->op == OP_CONST_FLOAT ||
           instruction->op == OP_CONST_STRING;
}

static Value constant_of(const Function *function, const Instr *instruction) {
    switch (instruction->op) {
        case OP_CONST_NIL: return NIL_VAL;
        case OP_CONST_TRUE: return BOOL_VAL(true);
        case OP_CONST_FALSE: return BOOL_VAL(false);
        default: return function->constants[instruction->c];
    }
}

static bool constant_int_value(const Function *function, const Instr *instruction,
                               int64_t *value) {
    if (instruction->op != OP_CONST_INT) return false;
    Value constant = constant_of(function, instruction);
    if (!IS_INT(constant)) return false;
    *value = constant.as.integer;
    return true;
}

static bool fits_int32(int64_t value) {
    return value >= INT32_MIN && value <= INT32_MAX;
}

static bool is_binary_arithmetic(uint16_t op) {
    return op == OP_ADD || op == OP_SUB || op == OP_MUL;
}

static bool is_binary_compare(uint16_t op) {
    return op == OP_LT || op == OP_LE || op == OP_GT || op == OP_GE ||
           op == OP_EQ || op == OP_NE;
}

static bool is_fused_jump(uint16_t op) {
    return op == OP_JLT_LOCAL_IMM || op == OP_JLE_LOCAL_IMM ||
           op == OP_JGT_LOCAL_IMM || op == OP_JGE_LOCAL_IMM ||
           op == OP_JEQ_LOCAL_IMM || op == OP_JNE_LOCAL_IMM;
}

static bool is_jump_instruction(uint16_t op) {
    return op == OP_JMP || op == OP_JZ || op == OP_JNZ ||
           is_fused_jump(op);
}

static double value_as_double(Value value) {
    return value.type == VAL_INT ? (double)value.as.integer : value.as.number;
}

static int compare_string_values(const ObjString *a, const ObjString *b) {
    int length = a->length < b->length ? a->length : b->length;
    int comparison = memcmp(a->chars, b->chars, (size_t)length);
    if (comparison != 0) return comparison;
    if (a->length < b->length) return -1;
    if (a->length > b->length) return 1;
    return 0;
}

static bool fold_arithmetic(Value a, Value b, uint16_t op, Value *result) {
    if (op == OP_ADD && a.type == VAL_OBJ && b.type == VAL_OBJ &&
        a.as.obj->type == OBJ_STRING && b.as.obj->type == OBJ_STRING) {
        return false; /* handled by the caller, which has the VM */
    }
    if (a.type == VAL_INT && b.type == VAL_INT) {
        if (op == OP_ADD) {
            *result = INT_VAL((int64_t)((uint64_t)a.as.integer +
                                        (uint64_t)b.as.integer));
        } else if (op == OP_SUB) {
            *result = INT_VAL((int64_t)((uint64_t)a.as.integer -
                                        (uint64_t)b.as.integer));
        } else {
            *result = INT_VAL((int64_t)((uint64_t)a.as.integer *
                                        (uint64_t)b.as.integer));
        }
        return true;
    }
    if (IS_NUMBER(a) && IS_NUMBER(b)) {
        double left = value_as_double(a);
        double right = value_as_double(b);
        *result = FLOAT_VAL(op == OP_ADD ? left + right
                                         : (op == OP_SUB ? left - right
                                                         : left * right));
        return true;
    }
    return false;
}

static bool fold_compare(Value a, Value b, uint16_t op, Value *result) {
    bool value = false;
    if (a.type == VAL_INT && b.type == VAL_INT) {
        if (op == OP_LT) value = a.as.integer < b.as.integer;
        else if (op == OP_LE) value = a.as.integer <= b.as.integer;
        else if (op == OP_GT) value = a.as.integer > b.as.integer;
        else if (op == OP_GE) value = a.as.integer >= b.as.integer;
        else if (op == OP_EQ) value = a.as.integer == b.as.integer;
        else if (op == OP_NE) value = a.as.integer != b.as.integer;
        else return false;
    } else if (IS_NUMBER(a) && IS_NUMBER(b)) {
        double left = value_as_double(a);
        double right = value_as_double(b);
        if (op == OP_LT) value = left < right;
        else if (op == OP_LE) value = left <= right;
        else if (op == OP_GT) value = left > right;
        else if (op == OP_GE) value = left >= right;
        else if (op == OP_EQ) value = left == right;
        else if (op == OP_NE) value = left != right;
        else return false;
    } else if (a.type == VAL_OBJ && b.type == VAL_OBJ &&
               a.as.obj->type == OBJ_STRING && b.as.obj->type == OBJ_STRING) {
        int comparison = compare_string_values((ObjString *)a.as.obj,
                                               (ObjString *)b.as.obj);
        if (op == OP_LT) value = comparison < 0;
        else if (op == OP_LE) value = comparison <= 0;
        else if (op == OP_GT) value = comparison > 0;
        else if (op == OP_GE) value = comparison >= 0;
        else if (op == OP_EQ) value = comparison == 0;
        else if (op == OP_NE) value = comparison != 0;
        else return false;
    } else if (op == OP_EQ || op == OP_NE) {
        bool equal = values_equal(a, b);
        value = op == OP_EQ ? equal : !equal;
    } else {
        return false;
    }
    *result = BOOL_VAL(value);
    return true;
}

static void emit_const(Function *function, Instr *out, uint16_t op,
                       Value value, int32_t line) {
    function_add_constant(function, value);
    out->op = op;
    out->a = 0;
    out->b = 0;
    out->c = function->const_count - 1;
    out->line = line;
}

static bool peephole_once(Function *function, VM *vm) {
    int count = function->code_count;
    if (count == 0) return false;
    Instr *code = function->code;
    bool *target = (bool *)xcalloc((size_t)count + 1, sizeof(bool));
    for (int i = 0; i < count; i++) {
        if (is_jump_instruction(code[i].op)) {
            int jump_target = is_fused_jump(code[i].op) ? code[i].b : code[i].c;
            if (jump_target >= 0 && jump_target <= count) {
                target[jump_target] = true;
            }
        }
    }

    Instr *out = (Instr *)xmalloc((size_t)(count + 1) * sizeof(Instr));
    int *map = (int *)xmalloc((size_t)(count + 1) * sizeof(int));
    int out_count = 0;
    int i = 0;

    while (i < count) {
        map[i] = out_count;
        Instr *p = &code[i];
        bool emitted = false;
        /* Fuse a local-immediate comparison with its following branch. */
        if (!emitted && i + 2 <= count && !target[i + 1] &&
            (p[0].op == OP_LT_LOCAL_IMM || p[0].op == OP_LE_LOCAL_IMM ||
             p[0].op == OP_GT_LOCAL_IMM || p[0].op == OP_GE_LOCAL_IMM ||
             p[0].op == OP_EQ_LOCAL_IMM || p[0].op == OP_NE_LOCAL_IMM) &&
            (p[1].op == OP_JZ || p[1].op == OP_JNZ) &&
            p[1].c >= 0 && p[1].c <= 65535) {
            bool on_true = p[1].op == OP_JNZ;
            uint16_t fused_op = 0;
            switch (p[0].op) {
                case OP_LT_LOCAL_IMM:
                    fused_op = on_true ? OP_JLT_LOCAL_IMM : OP_JGE_LOCAL_IMM;
                    break;
                case OP_LE_LOCAL_IMM:
                    fused_op = on_true ? OP_JLE_LOCAL_IMM : OP_JGT_LOCAL_IMM;
                    break;
                case OP_GT_LOCAL_IMM:
                    fused_op = on_true ? OP_JGT_LOCAL_IMM : OP_JLE_LOCAL_IMM;
                    break;
                case OP_GE_LOCAL_IMM:
                    fused_op = on_true ? OP_JGE_LOCAL_IMM : OP_JLT_LOCAL_IMM;
                    break;
                case OP_EQ_LOCAL_IMM:
                    fused_op = on_true ? OP_JEQ_LOCAL_IMM : OP_JNE_LOCAL_IMM;
                    break;
                case OP_NE_LOCAL_IMM:
                    fused_op = on_true ? OP_JNE_LOCAL_IMM : OP_JEQ_LOCAL_IMM;
                    break;
                default:
                    break;
            }
            if (fused_op != 0) {
                Instr fused;
                memset(&fused, 0, sizeof(fused));
                fused.op = fused_op;
                fused.a = p[0].a;
                fused.b = (uint16_t)p[1].c;
                fused.c = p[0].c;
                fused.line = p[0].line;
                out[out_count++] = fused;
                i += 2;
                emitted = true;
            }
        }

        /* LOAD d; LOAD arr; LOAD idx; GET_INDEX; ADD; STORE d. */
        if (!emitted && i + 6 <= count && !target[i + 1] && !target[i + 2] &&
            !target[i + 3] && !target[i + 4] && !target[i + 5] &&
            p[0].op == OP_LOAD && p[1].op == OP_LOAD && p[2].op == OP_LOAD &&
            p[3].op == OP_GET_INDEX && p[4].op == OP_ADD &&
            p[5].op == OP_STORE && p[0].c == p[5].c &&
            p[2].c >= 0 && p[2].c <= 65535 &&
            p[3].line >= 0 && p[3].line <= 65535) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            fused.op = OP_INDEX_ADD_TO_LOCAL;
            fused.a = (uint16_t)p[0].c;
            fused.b = (uint16_t)p[1].c;
            fused.c = (int32_t)((uint32_t)p[2].c |
                                ((uint32_t)p[3].line << 16));
            fused.line = p[4].line;
            out[out_count++] = fused;
            i += 6;
            emitted = true;
        }

        /* LOAD d; MUL_LOCALS x y; ADD; STORE d. */
        if (!emitted && i + 4 <= count && !target[i + 1] && !target[i + 2] &&
            !target[i + 3] && p[0].op == OP_LOAD &&
            p[1].op == OP_MUL_LOCALS && p[2].op == OP_ADD &&
            p[3].op == OP_STORE && p[0].c == p[3].c &&
            p[1].line >= 0 && p[1].line <= 65535) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            fused.op = OP_MUL_ADD_TO_LOCAL;
            fused.a = (uint16_t)p[0].c;
            fused.b = p[1].a;
            fused.c = (int32_t)((uint32_t)p[1].b |
                                ((uint32_t)p[1].line << 16));
            fused.line = p[2].line;
            out[out_count++] = fused;
            i += 4;
            emitted = true;
        }

        /* LOAD a; LOAD b; ADD/SUB/MUL; STORE c. */
        if (!emitted && i + 4 <= count && !target[i + 1] && !target[i + 2] &&
            !target[i + 3] && p[0].op == OP_LOAD && p[1].op == OP_LOAD &&
            (p[2].op == OP_ADD || p[2].op == OP_SUB || p[2].op == OP_MUL) &&
            p[3].op == OP_STORE) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            fused.op = p[2].op == OP_ADD
                           ? OP_ADD_LOCALS_STORE
                           : (p[2].op == OP_SUB ? OP_SUB_LOCALS_STORE
                                                : OP_MUL_LOCALS_STORE);
            fused.a = (uint16_t)p[0].c;
            fused.b = (uint16_t)p[1].c;
            fused.c = p[3].c;
            fused.line = p[2].line;
            out[out_count++] = fused;
            i += 4;
            emitted = true;
        }

        /* LOAD a; ADD; STORE a. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_LOAD && p[1].op == OP_ADD &&
            p[2].op == OP_STORE && p[0].c == p[2].c) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            fused.op = OP_ADD_TO_LOCAL;
            fused.a = (uint16_t)p[0].c;
            fused.line = p[1].line;
            out[out_count++] = fused;
            i += 3;
            emitted = true;
        }

        /* LOAD a; non-int (or out-of-range) constant; ADD/SUB/MUL. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_LOAD &&
            (p[1].op == OP_CONST_INT || p[1].op == OP_CONST_FLOAT ||
             p[1].op == OP_CONST_STRING) &&
            (p[2].op == OP_ADD || p[2].op == OP_SUB || p[2].op == OP_MUL)) {
            bool handled_by_imm = false;
            if (p[1].op == OP_CONST_INT) {
                int64_t immediate = 0;
                handled_by_imm = constant_int_value(function, &p[1], &immediate) &&
                                 fits_int32(immediate);
            }
            if (!handled_by_imm) {
                Instr fused;
                memset(&fused, 0, sizeof(fused));
                fused.op = p[2].op == OP_ADD
                               ? OP_ADD_LOCAL_CONST
                               : (p[2].op == OP_SUB ? OP_SUB_LOCAL_CONST
                                                    : OP_MUL_LOCAL_CONST);
                fused.a = (uint16_t)p[0].c;
                fused.c = p[1].c;
                fused.line = p[2].line;
                out[out_count++] = fused;
                i += 3;
                emitted = true;
            }
        }


        /* 4-instruction local update: LOAD x; CONST_INT c; ADD/SUB; STORE x */
        if (!emitted && i + 4 <= count &&
            !target[i + 1] && !target[i + 2] && !target[i + 3] &&
            p[0].op == OP_LOAD && p[1].op == OP_CONST_INT &&
            (p[2].op == OP_ADD || p[2].op == OP_SUB) &&
            p[3].op == OP_STORE && p[0].c == p[3].c) {
            int64_t immediate = 0;
            if (constant_int_value(function, &p[1], &immediate) &&
                fits_int32(immediate)) {
                Instr fused;
                memset(&fused, 0, sizeof(fused));
                fused.op = p[2].op == OP_ADD ? OP_ADD_LOCAL_IMM_STORE
                                             : OP_SUB_LOCAL_IMM_STORE;
                fused.a = (uint16_t)p[0].c;
                fused.c = (int32_t)immediate;
                fused.line = p[2].line;
                out[out_count++] = fused;
                i += 4;
                emitted = true;
            }
        }

        /* 3-instruction local + immediate arithmetic. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_LOAD && p[1].op == OP_CONST_INT &&
            (p[2].op == OP_ADD || p[2].op == OP_SUB || p[2].op == OP_MUL)) {
            int64_t immediate = 0;
            if (constant_int_value(function, &p[1], &immediate) &&
                fits_int32(immediate)) {
                Instr fused;
                memset(&fused, 0, sizeof(fused));
                fused.op = p[2].op == OP_ADD
                               ? OP_ADD_LOCAL_IMM
                               : (p[2].op == OP_SUB ? OP_SUB_LOCAL_IMM
                                                    : OP_MUL_LOCAL_IMM);
                fused.a = (uint16_t)p[0].c;
                fused.c = (int32_t)immediate;
                fused.line = p[2].line;
                out[out_count++] = fused;
                i += 3;
                emitted = true;
            }
        }

        /* 3-instruction local + immediate comparison. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_LOAD && p[1].op == OP_CONST_INT &&
            is_binary_compare(p[2].op) && p[2].op != OP_EQ && p[2].op != OP_NE) {
            int64_t immediate = 0;
            if (constant_int_value(function, &p[1], &immediate) &&
                fits_int32(immediate)) {
                Instr fused;
                memset(&fused, 0, sizeof(fused));
                switch (p[2].op) {
                    case OP_LT: fused.op = OP_LT_LOCAL_IMM; break;
                    case OP_LE: fused.op = OP_LE_LOCAL_IMM; break;
                    case OP_GT: fused.op = OP_GT_LOCAL_IMM; break;
                    default: fused.op = OP_GE_LOCAL_IMM; break;
                }
                fused.a = (uint16_t)p[0].c;
                fused.c = (int32_t)immediate;
                fused.line = p[2].line;
                out[out_count++] = fused;
                i += 3;
                emitted = true;
            }
        }
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_LOAD && p[1].op == OP_CONST_INT &&
            (p[2].op == OP_EQ || p[2].op == OP_NE)) {
            int64_t immediate = 0;
            if (constant_int_value(function, &p[1], &immediate) &&
                fits_int32(immediate)) {
                Instr fused;
                memset(&fused, 0, sizeof(fused));
                fused.op = p[2].op == OP_EQ ? OP_EQ_LOCAL_IMM
                                            : OP_NE_LOCAL_IMM;
                fused.a = (uint16_t)p[0].c;
                fused.c = (int32_t)immediate;
                fused.line = p[2].line;
                out[out_count++] = fused;
                i += 3;
                emitted = true;
            }
        }

        /* 3-instruction local arithmetic: LOAD x; LOAD y; OP. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_LOAD && p[1].op == OP_LOAD &&
            is_binary_arithmetic(p[2].op)) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            fused.op = p[2].op == OP_ADD
                           ? OP_ADD_LOCALS
                           : (p[2].op == OP_SUB ? OP_SUB_LOCALS
                                                : OP_MUL_LOCALS);
            fused.a = (uint16_t)p[0].c;
            fused.b = (uint16_t)p[1].c;
            fused.line = p[2].line;
            out[out_count++] = fused;
            i += 3;
            emitted = true;
        }

        /* 4-instruction global accumulation: GET_GLOBAL g; LOAD x; ADD; SET_GLOBAL g. */
        if (!emitted && i + 4 <= count &&
            !target[i + 1] && !target[i + 2] && !target[i + 3] &&
            p[0].op == OP_GET_GLOBAL && p[1].op == OP_LOAD &&
            p[2].op == OP_ADD && p[3].op == OP_SET_GLOBAL &&
            p[0].c == p[3].c) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            fused.op = OP_ADD_GLOBAL_LOCAL;
            fused.a = (uint16_t)p[1].c;
            fused.c = p[0].c;
            fused.line = p[2].line;
            out[out_count++] = fused;
            i += 4;
            emitted = true;
        }

        /* Fold three constants through arithmetic. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            is_const_instruction(&p[0]) && is_const_instruction(&p[1]) &&
            is_binary_arithmetic(p[2].op)) {
            Value a = constant_of(function, &p[0]);
            Value b = constant_of(function, &p[1]);
            Value result;
            if (fold_arithmetic(a, b, p[2].op, &result)) {
                Instr folded;
                memset(&folded, 0, sizeof(folded));
                if (result.type == VAL_INT) {
                    emit_const(function, &folded, OP_CONST_INT, result, p[2].line);
                } else {
                    emit_const(function, &folded, OP_CONST_FLOAT, result, p[2].line);
                }
                out[out_count++] = folded;
                i += 3;
                emitted = true;
            } else if (p[2].op == OP_ADD && a.type == VAL_OBJ &&
                       b.type == VAL_OBJ && a.as.obj->type == OBJ_STRING &&
                       b.as.obj->type == OBJ_STRING) {
                ObjString *joined = concat_strings(
                    vm, (ObjString *)a.as.obj, (ObjString *)b.as.obj);
                Instr folded;
                memset(&folded, 0, sizeof(folded));
                emit_const(function, &folded, OP_CONST_STRING,
                           OBJ_VAL(joined), p[2].line);
                out[out_count++] = folded;
                i += 3;
                emitted = true;
            }
        }

        /* Fold three constants through a comparison. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            is_const_instruction(&p[0]) && is_const_instruction(&p[1]) &&
            is_binary_compare(p[2].op)) {
            Value a = constant_of(function, &p[0]);
            Value b = constant_of(function, &p[1]);
            Value result;
            if (fold_compare(a, b, p[2].op, &result)) {
                Instr folded;
                memset(&folded, 0, sizeof(folded));
                folded.op = result.as.boolean ? OP_CONST_TRUE : OP_CONST_FALSE;
                folded.line = p[2].line;
                out[out_count++] = folded;
                i += 3;
                emitted = true;
            }
        }

        /* Fold a constant through NOT. */
        if (!emitted && i + 2 <= count && !target[i + 1] &&
            is_const_instruction(&p[0]) && p[1].op == OP_NOT) {
            Value value = constant_of(function, &p[0]);
            Instr folded;
            memset(&folded, 0, sizeof(folded));
            folded.op = value_is_falsey(value) ? OP_CONST_TRUE : OP_CONST_FALSE;
            folded.line = p[1].line;
            out[out_count++] = folded;
            i += 2;
            emitted = true;
        }

        /* Fold a constant integer through NEG. */
        if (!emitted && i + 2 <= count && !target[i + 1] &&
            p[0].op == OP_CONST_INT && p[1].op == OP_NEG) {
            Value value = constant_of(function, &p[0]);
            Value result = INT_VAL((int64_t)(0 - (uint64_t)value.as.integer));
            Instr folded;
            memset(&folded, 0, sizeof(folded));
            emit_const(function, &folded, OP_CONST_INT, result, p[1].line);
            out[out_count++] = folded;
            i += 2;
            emitted = true;
        }

        /* Fold LEN of a constant string. */
        if (!emitted && i + 2 <= count && !target[i + 1] &&
            p[0].op == OP_CONST_STRING && p[1].op == OP_LEN) {
            Value value = constant_of(function, &p[0]);
            Value result = INT_VAL(((ObjString *)value.as.obj)->length);
            Instr folded;
            memset(&folded, 0, sizeof(folded));
            emit_const(function, &folded, OP_CONST_INT, result, p[1].line);
            out[out_count++] = folded;
            i += 2;
            emitted = true;
        }

        /* Fold GET_INDEX on a constant string and a constant integer. */
        if (!emitted && i + 3 <= count && !target[i + 1] && !target[i + 2] &&
            p[0].op == OP_CONST_STRING && p[1].op == OP_CONST_INT &&
            p[2].op == OP_GET_INDEX) {
            Value string_value = constant_of(function, &p[0]);
            ObjString *string = (ObjString *)string_value.as.obj;
            int64_t position = constant_of(function, &p[1]).as.integer;
            if (position >= 0 && position < string->length) {
                ObjString *single =
                    copy_string(vm, string->chars + (int)position, 1);
                Instr folded;
                memset(&folded, 0, sizeof(folded));
                emit_const(function, &folded, OP_CONST_STRING,
                           OBJ_VAL(single), p[2].line);
                out[out_count++] = folded;
                i += 3;
                emitted = true;
            }
        }

        /* Fuse a constant and a binary operation on a runtime value. */
        if (!emitted && i + 2 <= count && !target[i + 1] &&
            is_const_instruction(&p[0]) &&
            (is_binary_arithmetic(p[1].op) || is_binary_compare(p[1].op))) {
            Instr fused;
            memset(&fused, 0, sizeof(fused));
            uint16_t op = 0;
            switch (p[1].op) {
                case OP_ADD: op = OP_ADD_CONST; break;
                case OP_SUB: op = OP_SUB_CONST; break;
                case OP_MUL: op = OP_MUL_CONST; break;
                case OP_LT: op = OP_LT_CONST; break;
                case OP_LE: op = OP_LE_CONST; break;
                case OP_GT: op = OP_GT_CONST; break;
                case OP_GE: op = OP_GE_CONST; break;
                case OP_EQ: op = OP_EQ_CONST; break;
                case OP_NE: op = OP_NE_CONST; break;
                default: break;
            }
            if (op != 0) {
                fused.op = op;
                fused.c = p[0].c;
                fused.line = p[1].line;
                out[out_count++] = fused;
                i += 2;
                emitted = true;
            }
        }

        if (!emitted) {
            out[out_count++] = *p;
            i++;
        }
    }

    map[count] = out_count;

    /* Remap jump targets to the compacted layout. */
    for (int index = 0; index < out_count; index++) {
        if (out[index].op == OP_JMP || out[index].op == OP_JZ ||
            out[index].op == OP_JNZ) {
            int old_target = out[index].c;
            if (old_target >= 0 && old_target <= count) {
                out[index].c = map[old_target];
            }
        } else if (is_fused_jump(out[index].op)) {
            int old_target = out[index].b;
            if (old_target >= 0 && old_target <= count) {
                out[index].b = (uint16_t)map[old_target];
            }
        }
    }

    bool changed = out_count != count;
    free(code);
    function->code = out;
    function->code_count = out_count;
    function->code_capacity = count + 1;
    free(map);
    free(target);
    return changed;
}

static void peephole(Function *function, VM *vm) {
    for (int pass = 0; pass < 6; pass++) {
        if (!peephole_once(function, vm)) break;
    }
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

    if (!loader.failed) {
        for (int i = 0; i < loader.function_count; i++) {
            peephole(loader.functions[i].function, vm);
        }
    }

    if (!loader.failed) {
        for (int i = 0; i < loader.function_count; i++) {
            Instr abort_instruction;
            memset(&abort_instruction, 0, sizeof(abort_instruction));
            abort_instruction.op = OP_ABORT;
            abort_instruction.line = 0;
            function_add_code(loader.functions[i].function, abort_instruction);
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
