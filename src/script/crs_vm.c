#include "script/crs_vm.h"

#include "platform/dmfm.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CRS_VM_STACK_MAX 256
#define CRS_VM_CALL_DEPTH 64
#define CRS_VM_DEFAULT_STEPS 200000
#define CRS_VM_SCRATCH_LIMIT (512u * 1024u)

struct crs_vm_frame {
    const struct crs_function *fn;
    int ip;
    struct crs_value *locals;
};

struct crs_vm {
    const struct crs_program *program;
    struct crs_host *host;
    struct dmfm_arena *scratch;
    struct crs_vm_frame frames[CRS_VM_CALL_DEPTH];
    int depth;
    struct crs_value stack[CRS_VM_STACK_MAX];
    int sp;
    int steps;
    int max_steps;
    int line;
    int col;
    char error[200];
};

static void vm_error(struct crs_vm *vm, const char *msg)
{
    if (vm->error[0] == '\0') {
        snprintf(vm->error, sizeof(vm->error), "%s", msg);
    }
}

static bool vm_push(struct crs_vm *vm, struct crs_value v)
{
    if (vm->sp >= CRS_VM_STACK_MAX) {
        vm_error(vm, "VM value stack overflow");
        return false;
    }
    vm->stack[vm->sp++] = v;
    return true;
}

static bool vm_pop(struct crs_vm *vm, struct crs_value *out)
{
    if (vm->sp <= 0) {
        vm_error(vm, "VM value stack underflow");
        return false;
    }
    *out = vm->stack[--vm->sp];
    return true;
}

static bool vm_peek(struct crs_vm *vm, struct crs_value *out)
{
    if (vm->sp <= 0) {
        vm_error(vm, "VM value stack underflow");
        return false;
    }
    *out = vm->stack[vm->sp - 1];
    return true;
}

static struct crs_value *vm_locals(struct crs_vm *vm)
{
    if (vm->depth <= 0 || vm->depth > CRS_VM_CALL_DEPTH) {
        return NULL;
    }
    return vm->frames[vm->depth - 1].locals;
}

static int vm_current_nlocals(struct crs_vm *vm)
{
    if (vm->depth <= 0 || vm->depth > CRS_VM_CALL_DEPTH) {
        return 0;
    }
    return vm->frames[vm->depth - 1].fn->nlocals;
}

static bool vm_scratch_check(struct crs_vm *vm)
{
    if (vm->scratch->live_bytes > CRS_VM_SCRATCH_LIMIT) {
        vm_error(vm, "script scratch memory limit exceeded");
        return false;
    }
    return true;
}

static bool vm_push_frame(struct crs_vm *vm, const struct crs_function *fn)
{
    if (vm->depth >= CRS_VM_CALL_DEPTH) {
        vm_error(vm, "maximum call depth exceeded");
        return false;
    }
    struct crs_value *locals = NULL;
    if (fn->nlocals > 0) {
        locals = dmfm_arena_calloc(vm->scratch, (size_t)fn->nlocals,
                                   sizeof(*locals));
        if (locals == NULL) {
            vm_error(vm, "out of script scratch memory");
            return false;
        }
    }
    if (!vm_scratch_check(vm)) {
        return false;
    }
    struct crs_vm_frame *frame = &vm->frames[vm->depth++];
    frame->fn = fn;
    frame->ip = 0;
    frame->locals = locals;
    return true;
}

static bool vm_binary_numeric(struct crs_vm *vm, const struct crs_value *a,
                              const struct crs_value *b, enum crs_opcode op,
                              struct crs_value *out)
{
    if (a->type != b->type) {
        vm_error(vm, "runtime type mismatch in arithmetic");
        return false;
    }
    if (a->type == CRS_VAL_I32) {
        int32_t r = 0;
        bool ok = false;
        switch (op) {
        case CRS_OP_ADD:
            ok = crs_value_i32_add(a->as.i32, b->as.i32, &r);
            break;
        case CRS_OP_SUB:
            ok = crs_value_i32_sub(a->as.i32, b->as.i32, &r);
            break;
        case CRS_OP_MUL:
            ok = crs_value_i32_mul(a->as.i32, b->as.i32, &r);
            break;
        case CRS_OP_DIV:
            ok = crs_value_i32_div(a->as.i32, b->as.i32, &r);
            break;
        case CRS_OP_MOD:
            ok = crs_value_i32_rem(a->as.i32, b->as.i32, &r);
            break;
        default:
            break;
        }
        if (!ok) {
            vm_error(vm, "i32 arithmetic overflow or division by zero");
            return false;
        }
        *out = crs_value_i32(r);
        return true;
    }
    if (a->type == CRS_VAL_F64) {
        double r = 0.0;
        if (op == CRS_OP_DIV || op == CRS_OP_MOD) {
            if (b->as.f64 == 0.0) {
                vm_error(vm, "f64 division by zero");
                return false;
            }
        }
        switch (op) {
        case CRS_OP_ADD:
            r = a->as.f64 + b->as.f64;
            break;
        case CRS_OP_SUB:
            r = a->as.f64 - b->as.f64;
            break;
        case CRS_OP_MUL:
            r = a->as.f64 * b->as.f64;
            break;
        case CRS_OP_DIV:
            r = a->as.f64 / b->as.f64;
            break;
        case CRS_OP_MOD:
            r = fmod(a->as.f64, b->as.f64);
            break;
        default:
            break;
        }
        *out = crs_value_f64(r);
        return true;
    }
    vm_error(vm, "arithmetic requires numeric values");
    return false;
}

static bool vm_concat_strings(struct crs_vm *vm, const struct crs_value *a,
                              const struct crs_value *b, struct crs_value *out)
{
    if (a->type != CRS_VAL_STRING || b->type != CRS_VAL_STRING) {
        vm_error(vm, "string concatenation requires String operands");
        return false;
    }
    const char *as = a->as.string != NULL ? a->as.string : "";
    const char *bs = b->as.string != NULL ? b->as.string : "";
    size_t alen = strlen(as);
    size_t blen = strlen(bs);
    char *buf = dmfm_arena_alloc(vm->scratch, alen + blen + 1);
    if (buf == NULL) {
        vm_error(vm, "out of script scratch memory");
        return false;
    }
    if (alen > 0) {
        dmfm_memcpy(buf, as, alen);
    }
    if (blen > 0) {
        dmfm_memcpy(buf + alen, bs, blen);
    }
    buf[alen + blen] = '\0';
    *out = crs_value_string(buf);
    return vm_scratch_check(vm);
}

static bool vm_compare(struct crs_vm *vm, const struct crs_value *a,
                       const struct crs_value *b, enum crs_opcode op,
                       struct crs_value *out)
{
    if (op == CRS_OP_EQ || op == CRS_OP_NE) {
        bool eq = crs_value_equal(a, b);
        *out = crs_value_bool(op == CRS_OP_EQ ? eq : !eq);
        return true;
    }
    if (a->type != b->type || (a->type != CRS_VAL_I32 && a->type != CRS_VAL_F64)) {
        vm_error(vm, "ordering comparison requires matching i32 or f64");
        return false;
    }
    bool result = false;
    if (a->type == CRS_VAL_I32) {
        if (op == CRS_OP_LT) {
            result = a->as.i32 < b->as.i32;
        } else if (op == CRS_OP_LE) {
            result = a->as.i32 <= b->as.i32;
        } else if (op == CRS_OP_GT) {
            result = a->as.i32 > b->as.i32;
        } else {
            result = a->as.i32 >= b->as.i32;
        }
    } else {
        if (op == CRS_OP_LT) {
            result = a->as.f64 < b->as.f64;
        } else if (op == CRS_OP_LE) {
            result = a->as.f64 <= b->as.f64;
        } else if (op == CRS_OP_GT) {
            result = a->as.f64 > b->as.f64;
        } else {
            result = a->as.f64 >= b->as.f64;
        }
    }
    *out = crs_value_bool(result);
    return true;
}

int crs_vm_execute(const struct crs_program *program, struct crs_host *host,
                   struct dmfm_arena *scratch, int max_steps,
                   struct crs_vm_result *result)
{
    if (result != NULL) {
        dmfm_memset(result, 0, sizeof(*result));
    }
    if (program == NULL || host == NULL || scratch == NULL || result == NULL) {
        return -1;
    }
    struct crs_vm vm;
    dmfm_memset(&vm, 0, sizeof(vm));
    vm.program = program;
    vm.host = host;
    vm.scratch = scratch;
    vm.max_steps = max_steps > 0 ? max_steps : CRS_VM_DEFAULT_STEPS;
    if (!vm_push_frame(&vm, &program->main_func)) {
        snprintf(result->error, sizeof(result->error), "%s", vm.error);
        result->line = vm.line;
        result->col = vm.col;
        return -1;
    }

    bool running = true;
    while (running && vm.error[0] == '\0') {
        if (vm.depth <= 0) {
            vm_error(&vm, "VM has no active frame");
            break;
        }
        struct crs_vm_frame *frame = &vm.frames[vm.depth - 1];
        const struct crs_function *fn = frame->fn;
        if (frame->ip < 0 || frame->ip >= fn->code_len) {
            vm_error(&vm, "instruction pointer out of range");
            break;
        }
        const struct crs_instr *ins = &fn->code[frame->ip];
        vm.line = ins->line;
        vm.col = ins->col;
        if (++vm.steps > vm.max_steps) {
            vm_error(&vm, "execution step limit exceeded");
            break;
        }
        frame->ip++;

        switch (ins->op) {
        case CRS_OP_CONST:
            if (ins->a < 0 || ins->a >= program->nconstants) {
                vm_error(&vm, "constant index out of range");
                break;
            }
            vm_push(&vm, program->constants[ins->a]);
            break;
        case CRS_OP_UNIT:
            vm_push(&vm, crs_value_unit());
            break;
        case CRS_OP_LOAD_LOCAL: {
            struct crs_value *locals = vm_locals(&vm);
            int nlocals = vm_current_nlocals(&vm);
            if (locals == NULL || ins->a < 0 || ins->a >= nlocals) {
                vm_error(&vm, "local slot out of range");
                break;
            }
            vm_push(&vm, locals[ins->a]);
            break;
        }
        case CRS_OP_STORE_LOCAL: {
            struct crs_value v = { 0 };
            if (!vm_pop(&vm, &v)) {
                break;
            }
            struct crs_value *locals = vm_locals(&vm);
            int nlocals = vm_current_nlocals(&vm);
            if (locals == NULL || ins->a < 0 || ins->a >= nlocals) {
                vm_error(&vm, "local slot out of range");
                break;
            }
            locals[ins->a] = v;
            break;
        }
        case CRS_OP_POP: {
            struct crs_value tmp = { 0 };
            vm_pop(&vm, &tmp);
            break;
        }
        case CRS_OP_DUP: {
            struct crs_value top = { 0 };
            if (vm_peek(&vm, &top)) {
                vm_push(&vm, top);
            }
            break;
        }
        case CRS_OP_ADD: {
            struct crs_value b = { 0 }, a = { 0 }, out = { 0 };
            if (!vm_pop(&vm, &b) || !vm_pop(&vm, &a)) {
                break;
            }
            if (a.type == CRS_VAL_STRING || b.type == CRS_VAL_STRING) {
                if (vm_concat_strings(&vm, &a, &b, &out)) {
                    vm_push(&vm, out);
                }
            } else if (vm_binary_numeric(&vm, &a, &b, ins->op, &out)) {
                vm_push(&vm, out);
            }
            break;
        }
        case CRS_OP_SUB:
        case CRS_OP_MUL:
        case CRS_OP_DIV:
        case CRS_OP_MOD: {
            struct crs_value b = { 0 }, a = { 0 }, out = { 0 };
            if (!vm_pop(&vm, &b) || !vm_pop(&vm, &a)) {
                break;
            }
            if (vm_binary_numeric(&vm, &a, &b, ins->op, &out)) {
                vm_push(&vm, out);
            }
            break;
        }
        case CRS_OP_NEG: {
            struct crs_value a = { 0 }, out = { 0 };
            if (!vm_pop(&vm, &a)) {
                break;
            }
            if (a.type == CRS_VAL_I32) {
                if (a.as.i32 == INT32_MIN) {
                    vm_error(&vm, "i32 arithmetic overflow");
                    break;
                }
                out = crs_value_i32(-a.as.i32);
            } else if (a.type == CRS_VAL_F64) {
                out = crs_value_f64(-a.as.f64);
            } else {
                vm_error(&vm, "unary '-' requires i32 or f64");
                break;
            }
            vm_push(&vm, out);
            break;
        }
        case CRS_OP_NOT: {
            struct crs_value a = { 0 }, out = { 0 };
            if (!vm_pop(&vm, &a)) {
                break;
            }
            if (a.type != CRS_VAL_BOOL) {
                vm_error(&vm, "unary '!' requires bool");
                break;
            }
            out = crs_value_bool(!a.as.boolean);
            vm_push(&vm, out);
            break;
        }
        case CRS_OP_TO_STRING: {
            struct crs_value v = { 0 };
            if (!vm_pop(&vm, &v)) {
                break;
            }
            char *s = crs_value_to_string(vm.scratch, &v);
            if (s == NULL) {
                vm_error(&vm, "out of script scratch memory");
                break;
            }
            if (!vm_scratch_check(&vm)) {
                break;
            }
            vm_push(&vm, crs_value_string(s));
            break;
        }
        case CRS_OP_EQ:
        case CRS_OP_NE:
        case CRS_OP_LT:
        case CRS_OP_LE:
        case CRS_OP_GT:
        case CRS_OP_GE: {
            struct crs_value b = { 0 }, a = { 0 }, out = { 0 };
            if (!vm_pop(&vm, &b) || !vm_pop(&vm, &a)) {
                break;
            }
            if (vm_compare(&vm, &a, &b, ins->op, &out)) {
                vm_push(&vm, out);
            }
            break;
        }
        case CRS_OP_JUMP:
            if (ins->a < 0 || ins->a > fn->code_len) {
                vm_error(&vm, "jump target out of range");
                break;
            }
            frame->ip = ins->a;
            break;
        case CRS_OP_JUMP_IF_FALSE:
        case CRS_OP_JUMP_IF_TRUE: {
            struct crs_value v = { 0 };
            if (!vm_pop(&vm, &v)) {
                break;
            }
            if (v.type != CRS_VAL_BOOL) {
                vm_error(&vm, "branch condition must be bool");
                break;
            }
            bool jump = ins->op == CRS_OP_JUMP_IF_FALSE ? !v.as.boolean : v.as.boolean;
            if (jump) {
                if (ins->a < 0 || ins->a > fn->code_len) {
                    vm_error(&vm, "jump target out of range");
                    break;
                }
                frame->ip = ins->a;
            }
            break;
        }
        case CRS_OP_CALL: {
            if (ins->a < 0 || ins->a >= program->nfunctions) {
                vm_error(&vm, "function index out of range");
                break;
            }
            const struct crs_function *callee = &program->functions[ins->a];
            if (ins->b != callee->nparams || ins->b < 0 || ins->b > 16) {
                vm_error(&vm, "argument count mismatch");
                break;
            }
            struct crs_value argv[16] = { { 0 } };
            for (int i = ins->b - 1; i >= 0; i--) {
                if (!vm_pop(&vm, &argv[i])) {
                    break;
                }
            }
            if (vm.error[0] != '\0') {
                break;
            }
            if (!vm_push_frame(&vm, callee)) {
                break;
            }
            struct crs_value *locals = vm.frames[vm.depth - 1].locals;
            for (int i = 0; i < callee->nparams; i++) {
                if (locals != NULL && i < callee->nlocals) {
                    locals[i] = argv[i];
                }
            }
            break;
        }
        case CRS_OP_HOST_CALL: {
            if (ins->b < 0 || ins->b > 8) {
                vm_error(&vm, "host call argument count invalid");
                break;
            }
            struct crs_value args[8] = { { 0 } };
            for (int i = ins->b - 1; i >= 0; i--) {
                if (!vm_pop(&vm, &args[i])) {
                    break;
                }
            }
            if (vm.error[0] != '\0') {
                break;
            }
            struct crs_value out = crs_value_unit();
            char herr[160];
            herr[0] = '\0';
            int rc = crs_host_call(vm.host, vm.scratch, (enum crs_host_method)ins->a,
                                   args, ins->b, &out, herr, sizeof(herr));
            if (rc != 0) {
                vm_error(&vm, herr[0] != '\0' ? herr : "host call failed");
                break;
            }
            if (!vm_scratch_check(&vm)) {
                break;
            }
            vm_push(&vm, out);
            break;
        }
        case CRS_OP_RETURN: {
            struct crs_value ret = { 0 };
            if (!vm_pop(&vm, &ret)) {
                break;
            }
            enum crs_type_kind expected = frame->fn->return_type;
            if (expected != CRS_TYPE_ERROR && (int)ret.type != (int)expected) {
                vm_error(&vm, "function returned a value of the wrong type");
                break;
            }
            vm.depth--;
            if (vm.depth < 0) {
                running = false;
                break;
            }
            vm_push(&vm, ret);
            break;
        }
        case CRS_OP_HALT:
            running = false;
            break;
        default:
            vm_error(&vm, "unknown bytecode opcode");
            break;
        }
    }

    result->ok = vm.error[0] == '\0';
    result->steps = vm.steps;
    result->line = vm.line;
    result->col = vm.col;
    snprintf(result->error, sizeof(result->error), "%s", vm.error);
    return result->ok ? 0 : -1;
}
