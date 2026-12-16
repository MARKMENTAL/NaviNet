#include "script/crs_vm.h"

#include "platform/dmfm.h"
#include "script/crs_builtins.h"
#include "script/crs_heap.h"
#include "script/crs_rand.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CRS_VM_STACK_MAX 256
#define CRS_VM_CALL_DEPTH 64
#define CRS_VM_DEFAULT_STEPS 200000
#define CRS_VM_SCRATCH_LIMIT (512u * 1024u)

struct crs_vm_frame {
    const struct crs_program *program;
    const struct crs_function *fn;
    int ip;
    struct crs_cell *locals;
    struct crs_cell **upvalues;
};

struct crs_vm {
    struct crs_host *host;
    struct dmfm_arena *scratch;
    struct dmfm_arena *page;
    struct crs_vm_frame frames[CRS_VM_CALL_DEPTH];
    int depth;
    struct crs_value stack[CRS_VM_STACK_MAX];
    int sp;
    int steps;
    int max_steps;
    int line;
    int col;
    int stop_depth;
    struct crs_value nested_return;
    bool nested_return_valid;
    bool halted;
    char error[200];
};

static void vm_error(struct crs_vm *vm, const char *msg)
{
    if (vm->error[0] == '\0') {
        snprintf(vm->error, sizeof(vm->error), "%s", msg);
    }
}

static bool vm_charge(struct crs_vm *vm, int units)
{
    if (units < 0) {
        units = 0;
    }
    if (vm->steps > vm->max_steps - units) {
        vm->steps = vm->max_steps + 1;
        vm_error(vm, "execution step limit exceeded");
        return false;
    }
    vm->steps += units;
    return true;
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

static bool vm_scratch_check(struct crs_vm *vm)
{
    if (vm->scratch->live_bytes > CRS_VM_SCRATCH_LIMIT) {
        vm_error(vm, "script scratch memory limit exceeded");
        return false;
    }
    return true;
}

static bool vm_push_frame(struct crs_vm *vm, const struct crs_program *program,
                          const struct crs_function *fn, struct crs_cell **upvalues)
{
    if (vm->depth >= CRS_VM_CALL_DEPTH) {
        vm_error(vm, "maximum call depth exceeded");
        return false;
    }
    struct crs_cell *locals = NULL;
    if (fn->nlocals > 0) {
        locals = dmfm_arena_calloc(vm->scratch, (size_t)fn->nlocals, sizeof(*locals));
        if (locals == NULL) {
            vm_error(vm, "out of script scratch memory");
            return false;
        }
    }
    if (!vm_scratch_check(vm)) {
        return false;
    }
    struct crs_vm_frame *frame = &vm->frames[vm->depth++];
    frame->program = program;
    frame->fn = fn;
    frame->ip = 0;
    frame->locals = locals;
    frame->upvalues = upvalues;
    return true;
}

static bool vm_type_matches(enum crs_type_kind expected, enum crs_value_type actual)
{
    switch (expected) {
    case CRS_TYPE_UNIT:
        return actual == CRS_VAL_UNIT;
    case CRS_TYPE_BOOL:
        return actual == CRS_VAL_BOOL;
    case CRS_TYPE_I32:
        return actual == CRS_VAL_I32;
    case CRS_TYPE_F64:
        return actual == CRS_VAL_F64;
    case CRS_TYPE_STRING:
        return actual == CRS_VAL_STRING;
    case CRS_TYPE_CHAR:
        return actual == CRS_VAL_CHAR;
    case CRS_TYPE_ELEMENT:
        return actual == CRS_VAL_ELEMENT;
    case CRS_TYPE_FUNCTION:
        return actual == CRS_VAL_FUNCTION;
    case CRS_TYPE_VEC:
        return actual == CRS_VAL_VEC;
    case CRS_TYPE_ARRAY:
        return actual == CRS_VAL_ARRAY;
    case CRS_TYPE_TUPLE:
        return actual == CRS_VAL_TUPLE;
    case CRS_TYPE_MAP:
        return actual == CRS_VAL_MAP;
    case CRS_TYPE_OPTION:
    case CRS_TYPE_RESULT:
        return actual == CRS_VAL_ENUM;
    case CRS_TYPE_ITERATOR:
        return actual == CRS_VAL_ITERATOR;
    case CRS_TYPE_RNG:
        return actual == CRS_VAL_RNG;
    case CRS_TYPE_RANGE:
        return actual == CRS_VAL_RANGE;
    default:
        return false;
    }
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

static void vm_exec_step(struct crs_vm *vm);

static bool vm_new_seq(struct crs_vm *vm, int elem_kind, bool fixed,
                       struct crs_seq **out)
{
    struct crs_seq *seq = dmfm_arena_calloc(vm->scratch, 1, sizeof(*seq));
    if (seq == NULL) {
        vm_error(vm, "out of script scratch memory");
        return false;
    }
    seq->elem_kind = elem_kind;
    seq->fixed = fixed;
    seq->persistent = false;
    if (!vm_scratch_check(vm)) {
        return false;
    }
    *out = seq;
    return true;
}

static bool vm_seq_reserve(struct crs_vm *vm, struct crs_seq *seq, int need)
{
    if (need <= seq->cap) {
        return true;
    }
    int cap = seq->cap > 0 ? seq->cap : 4;
    while (cap < need) {
        if (cap > INT_MAX / 2) {
            vm_error(vm, "collection too large");
            return false;
        }
        cap *= 2;
    }
    struct dmfm_arena *arena = seq->persistent ? vm->page : vm->scratch;
    if (arena == NULL) {
        vm_error(vm, "script page memory is unavailable");
        return false;
    }
    struct crs_value *items = dmfm_arena_calloc(arena, (size_t)cap, sizeof(*items));
    if (items == NULL) {
        vm_error(vm, "out of script collection memory");
        return false;
    }
    if (seq->len > 0 && seq->items != NULL) {
        dmfm_memcpy(items, seq->items, (size_t)seq->len * sizeof(*items));
    }
    seq->items = items;
    seq->cap = cap;
    return seq->persistent || vm_scratch_check(vm);
}

static bool vm_new_map(struct crs_vm *vm, struct crs_map **out)
{
    struct crs_map *map = dmfm_arena_calloc(vm->scratch, 1, sizeof(*map));
    if (map == NULL) {
        vm_error(vm, "out of script scratch memory");
        return false;
    }
    map->persistent = false;
    if (!vm_scratch_check(vm)) {
        return false;
    }
    *out = map;
    return true;
}

static bool vm_map_reserve(struct crs_vm *vm, struct crs_map *map, int need)
{
    if (need <= map->cap) {
        return true;
    }
    int cap = map->cap > 0 ? map->cap : 4;
    while (cap < need) {
        if (cap > INT_MAX / 2) {
            vm_error(vm, "map too large");
            return false;
        }
        cap *= 2;
    }
    struct dmfm_arena *arena = map->persistent ? vm->page : vm->scratch;
    if (arena == NULL) {
        vm_error(vm, "script page memory is unavailable");
        return false;
    }
    struct crs_map_entry *entries =
        dmfm_arena_calloc(arena, (size_t)cap, sizeof(*entries));
    if (entries == NULL) {
        vm_error(vm, "out of script map memory");
        return false;
    }
    if (map->len > 0 && map->entries != NULL) {
        dmfm_memcpy(entries, map->entries, (size_t)map->len * sizeof(*entries));
    }
    map->entries = entries;
    map->cap = cap;
    return map->persistent || vm_scratch_check(vm);
}

static int vm_map_find_entry(const struct crs_map *map, const struct crs_value *key)
{
    if (map == NULL || key == NULL) {
        return -1;
    }
    for (int i = 0; i < map->len; i++) {
        if (crs_value_equal(&map->entries[i].key, key)) {
            return i;
        }
    }
    return -1;
}

static bool vm_promote_store(struct crs_vm *vm, bool persistent, struct crs_value *value)
{
    if (!persistent) {
        return true;
    }
    if (vm->page == NULL) {
        vm_error(vm, "script page memory is unavailable");
        return false;
    }
    struct crs_value promoted;
    dmfm_memset(&promoted, 0, sizeof(promoted));
    if (!crs_host_promote(vm->host, value, &promoted)) {
        vm_error(vm, "out of script page memory");
        return false;
    }
    *value = promoted;
    return true;
}

static struct crs_value vm_make_enum_value(struct crs_vm *vm, int tag,
                                           bool has_payload,
                                           const struct crs_value *payload)
{
    struct crs_enum *en = dmfm_arena_calloc(vm->scratch, 1, sizeof(*en));
    if (en == NULL) {
        vm_error(vm, "out of script scratch memory");
        return crs_value_unit();
    }
    en->tag = tag;
    en->has_payload = has_payload;
    en->payload = has_payload && payload != NULL ? *payload : crs_value_unit();
    en->persistent = false;
    if (!vm_scratch_check(vm)) {
        return crs_value_unit();
    }
    return crs_value_enum(en);
}

static struct crs_value vm_make_option(struct crs_vm *vm, bool some,
                                       const struct crs_value *payload)
{
    return vm_make_enum_value(vm, some ? 0 : 1, some, payload);
}

static bool vm_call_value(struct crs_vm *vm, const struct crs_value *callee_val,
                          int argc, const struct crs_value *argv,
                          struct crs_value *out)
{
    if (callee_val == NULL || callee_val->type != CRS_VAL_FUNCTION ||
        callee_val->as.closure == NULL) {
        vm_error(vm, "attempt to call non-function value");
        return false;
    }
    const struct crs_closure *closure = callee_val->as.closure;
    if (closure->program == NULL || closure->function_index < 0 ||
        closure->function_index >= closure->program->nfunctions) {
        vm_error(vm, "invalid function value");
        return false;
    }
    const struct crs_function *fn =
        &closure->program->functions[closure->function_index];
    if (argc != fn->nparams) {
        vm_error(vm, "argument count mismatch");
        return false;
    }
    int caller_depth = vm->depth;
    if (!vm_push_frame(vm, closure->program, fn, closure->upvalues)) {
        return false;
    }
    struct crs_vm_frame *nf = &vm->frames[vm->depth - 1];
    for (int i = 0; i < argc; i++) {
        if (nf->locals != NULL && i < fn->nlocals) {
            nf->locals[i].value = argv[i];
        }
    }
    int saved_stop = vm->stop_depth;
    bool saved_valid = vm->nested_return_valid;
    vm->stop_depth = caller_depth;
    vm->nested_return_valid = false;
    while (vm->depth > caller_depth && !vm->halted && vm->error[0] == '\0') {
        vm_exec_step(vm);
    }
    vm->stop_depth = saved_stop;
    bool have_result = vm->nested_return_valid;
    struct crs_value result = vm->nested_return;
    vm->nested_return_valid = saved_valid;
    if (vm->error[0] != '\0') {
        return false;
    }
    if (!have_result) {
        vm_error(vm, "callback did not return a value");
        return false;
    }
    if (out != NULL) {
        *out = result;
    }
    return true;
}

static bool vm_iter_next(struct crs_vm *vm, struct crs_iterator *it, bool *has,
                         struct crs_value *out)
{
    if (it == NULL) {
        vm_error(vm, "invalid iterator");
        return false;
    }
    *has = false;
    switch (it->kind) {
    case CRS_ITER_SOURCE_SEQ:
        if (!vm_charge(vm, 1)) {
            return false;
        }
        if (it->seq == NULL || it->index >= it->seq->len) {
            return true;
        }
        *out = it->seq->items[it->index++];
        *has = true;
        return true;
    case CRS_ITER_SOURCE_MAP:
        if (!vm_charge(vm, 1)) {
            return false;
        }
        if (it->map == NULL || it->index >= it->map->len) {
            return true;
        }
        {
            struct crs_tuple *tuple =
                dmfm_arena_calloc(vm->scratch, 1, sizeof(*tuple));
            if (tuple == NULL) {
                vm_error(vm, "out of script scratch memory");
                return false;
            }
            tuple->len = 2;
            tuple->items = dmfm_arena_calloc(vm->scratch, 2, sizeof(*tuple->items));
            if (tuple->items == NULL) {
                vm_error(vm, "out of script scratch memory");
                return false;
            }
            tuple->items[0] = it->map->entries[it->index].key;
            tuple->items[1] = it->map->entries[it->index].value;
            tuple->persistent = false;
            it->index++;
            *out = crs_value_tuple(tuple);
            *has = true;
            return vm_scratch_check(vm);
        }
    case CRS_ITER_MAP: {
        bool up_has = false;
        struct crs_value in = { 0 };
        if (!vm_iter_next(vm, it->upstream, &up_has, &in)) {
            return false;
        }
        if (!up_has) {
            return true;
        }
        struct crs_value out_val = { 0 };
        if (!vm_call_value(vm, &it->closure, 1, &in, &out_val)) {
            return false;
        }
        *out = out_val;
        *has = true;
        return true;
    }
    case CRS_ITER_FILTER:
        for (;;) {
            bool up_has = false;
            struct crs_value in = { 0 };
            if (!vm_iter_next(vm, it->upstream, &up_has, &in)) {
                return false;
            }
            if (!up_has) {
                return true;
            }
            struct crs_value res = { 0 };
            if (!vm_call_value(vm, &it->closure, 1, &in, &res)) {
                return false;
            }
            if (res.type != CRS_VAL_BOOL) {
                vm_error(vm, "filter callback must return bool");
                return false;
            }
            if (res.as.boolean) {
                *out = in;
                *has = true;
                return true;
            }
        }
    case CRS_ITER_TAKE: {
        if (it->remaining <= 0) {
            return true;
        }
        bool up_has = false;
        struct crs_value in = { 0 };
        if (!vm_iter_next(vm, it->upstream, &up_has, &in)) {
            return false;
        }
        if (!up_has) {
            return true;
        }
        it->remaining--;
        *out = in;
        *has = true;
        return true;
    }
    case CRS_ITER_SKIP:
        while (it->remaining > 0) {
            bool up_has = false;
            struct crs_value in = { 0 };
            if (!vm_iter_next(vm, it->upstream, &up_has, &in)) {
                return false;
            }
            if (!up_has) {
                return true;
            }
            it->remaining--;
        }
        return vm_iter_next(vm, it->upstream, has, out);
    }
    return true;
}

static bool vm_new_iterator(struct crs_vm *vm, struct crs_iterator **out)
{
    struct crs_iterator *it = dmfm_arena_calloc(vm->scratch, 1, sizeof(*it));
    if (it == NULL) {
        vm_error(vm, "out of script scratch memory");
        return false;
    }
    it->persistent = false;
    if (!vm_scratch_check(vm)) {
        return false;
    }
    *out = it;
    return true;
}

static bool vm_builtin_static(struct crs_vm *vm, int id, int elem_kind,
                              struct crs_value *out)
{
    if (id == CRS_BM_STATIC_VEC_NEW) {
        struct crs_seq *seq = NULL;
        if (!vm_new_seq(vm, elem_kind, false, &seq)) {
            return false;
        }
        *out = crs_value_vec(seq);
        return true;
    }
    if (id == CRS_BM_STATIC_MAP_NEW) {
        struct crs_map *map = NULL;
        if (!vm_new_map(vm, &map)) {
            return false;
        }
        *out = crs_value_map(map);
        return true;
    }
    if (id == CRS_BM_STATIC_RAND_RNG) {
        struct crs_rng *rng = crs_rng_create(vm->scratch);
        if (rng == NULL) {
            vm_error(vm, "out of script scratch memory");
            return false;
        }
        *out = crs_value_rng(rng);
        return vm_scratch_check(vm);
    }
    vm_error(vm, "unknown static builtin");
    return false;
}

static bool vm_builtin_call(struct crs_vm *vm, int id, const struct crs_value *args,
                            int nargs, struct crs_value *out)
{
    if (nargs < 1) {
        vm_error(vm, "builtin call missing receiver");
        return false;
    }
    const struct crs_value *recv = &args[0];
    if (id == CRS_BM_LEN || id == CRS_BM_IS_EMPTY) {
        int len = 0;
        if (recv->type == CRS_VAL_VEC || recv->type == CRS_VAL_ARRAY) {
            if (recv->as.seq == NULL) {
                vm_error(vm, "invalid collection");
                return false;
            }
            len = recv->as.seq->len;
        } else if (recv->type == CRS_VAL_MAP) {
            if (recv->as.map == NULL) {
                vm_error(vm, "invalid map");
                return false;
            }
            len = recv->as.map->len;
        } else {
            vm_error(vm, "len/is_empty requires a collection");
            return false;
        }
        *out = id == CRS_BM_LEN ? crs_value_i32(len) : crs_value_bool(len == 0);
        return true;
    }
    if (recv->type == CRS_VAL_VEC || recv->type == CRS_VAL_ARRAY) {
        if (recv->as.seq == NULL) {
            vm_error(vm, "invalid sequence");
            return false;
        }
        struct crs_seq *seq = recv->as.seq;
        switch (id) {
        case CRS_BM_PUSH: {
            if (nargs != 2 || seq->fixed) {
                vm_error(vm, "invalid push call");
                return false;
            }
            struct crs_value val = args[1];
            if (!vm_promote_store(vm, seq->persistent, &val) ||
                !vm_seq_reserve(vm, seq, seq->len + 1)) {
                return false;
            }
            seq->items[seq->len++] = val;
            *out = crs_value_unit();
            return true;
        }
        case CRS_BM_POP: {
            if (nargs != 1 || seq->fixed) {
                vm_error(vm, "invalid pop call");
                return false;
            }
            if (seq->len == 0) {
                *out = vm_make_option(vm, false, NULL);
            } else {
                struct crs_value val = seq->items[--seq->len];
                *out = vm_make_option(vm, true, &val);
            }
            return vm->error[0] == '\0';
        }
        case CRS_BM_GET: {
            if (nargs != 2 || args[1].type != CRS_VAL_I32) {
                vm_error(vm, "get expects an i32 index");
                return false;
            }
            int idx = args[1].as.i32;
            if (idx < 0 || idx >= seq->len) {
                *out = vm_make_option(vm, false, NULL);
            } else {
                struct crs_value val = seq->items[idx];
                *out = vm_make_option(vm, true, &val);
            }
            return vm->error[0] == '\0';
        }
        case CRS_BM_SET: {
            if (nargs != 3 || args[1].type != CRS_VAL_I32) {
                vm_error(vm, "set expects index and value");
                return false;
            }
            int idx = args[1].as.i32;
            if (idx < 0 || idx >= seq->len) {
                vm_error(vm, "index out of bounds");
                return false;
            }
            struct crs_value val = args[2];
            if (!vm_promote_store(vm, seq->persistent, &val)) {
                return false;
            }
            seq->items[idx] = val;
            *out = crs_value_unit();
            return true;
        }
        case CRS_BM_INSERT: {
            if (nargs != 3 || seq->fixed || args[1].type != CRS_VAL_I32) {
                vm_error(vm, "invalid insert call");
                return false;
            }
            int idx = args[1].as.i32;
            if (idx < 0 || idx > seq->len) {
                vm_error(vm, "insert index out of bounds");
                return false;
            }
            struct crs_value val = args[2];
            if (!vm_promote_store(vm, seq->persistent, &val) ||
                !vm_seq_reserve(vm, seq, seq->len + 1)) {
                return false;
            }
            if (idx < seq->len) {
                dmfm_memmove(&seq->items[idx + 1], &seq->items[idx],
                             (size_t)(seq->len - idx) * sizeof(*seq->items));
            }
            seq->items[idx] = val;
            seq->len++;
            *out = crs_value_unit();
            return true;
        }
        case CRS_BM_REMOVE: {
            if (nargs != 2 || seq->fixed || args[1].type != CRS_VAL_I32) {
                vm_error(vm, "invalid remove call");
                return false;
            }
            int idx = args[1].as.i32;
            if (idx < 0 || idx >= seq->len) {
                vm_error(vm, "remove index out of bounds");
                return false;
            }
            *out = seq->items[idx];
            if (idx + 1 < seq->len) {
                dmfm_memmove(&seq->items[idx], &seq->items[idx + 1],
                             (size_t)(seq->len - idx - 1) * sizeof(*seq->items));
            }
            seq->len--;
            return true;
        }
        case CRS_BM_ITER: {
            if (nargs != 1) {
                vm_error(vm, "iter expects no arguments");
                return false;
            }
            struct crs_iterator *it = NULL;
            if (!vm_new_iterator(vm, &it)) {
                return false;
            }
            it->kind = CRS_ITER_SOURCE_SEQ;
            it->seq = seq;
            it->elem_kind = seq->elem_kind;
            *out = crs_value_iterator(it);
            return true;
        }
        default:
            break;
        }
    }
    if (recv->type == CRS_VAL_MAP) {
        if (recv->as.map == NULL) {
            vm_error(vm, "invalid map");
            return false;
        }
        struct crs_map *map = recv->as.map;
        switch (id) {
        case CRS_BM_MAP_INSERT: {
            if (nargs != 3) {
                vm_error(vm, "map insert expects key and value");
                return false;
            }
            int idx = vm_map_find_entry(map, &args[1]);
            if (idx >= 0) {
                struct crs_value val = args[2];
                if (!vm_promote_store(vm, map->persistent, &val)) {
                    return false;
                }
                map->entries[idx].value = val;
            } else {
                struct crs_value key = args[1];
                struct crs_value val = args[2];
                if (!vm_map_reserve(vm, map, map->len + 1) ||
                    !vm_promote_store(vm, map->persistent, &key) ||
                    !vm_promote_store(vm, map->persistent, &val)) {
                    return false;
                }
                map->entries[map->len].key = key;
                map->entries[map->len].value = val;
                map->len++;
            }
            *out = crs_value_unit();
            return true;
        }
        case CRS_BM_MAP_GET: {
            if (nargs != 2) {
                vm_error(vm, "map get expects a key");
                return false;
            }
            int idx = vm_map_find_entry(map, &args[1]);
            if (idx < 0) {
                *out = vm_make_option(vm, false, NULL);
            } else {
                struct crs_value val = map->entries[idx].value;
                *out = vm_make_option(vm, true, &val);
            }
            return vm->error[0] == '\0';
        }
        case CRS_BM_MAP_CONTAINS_KEY: {
            if (nargs != 2) {
                vm_error(vm, "contains_key expects a key");
                return false;
            }
            *out = crs_value_bool(vm_map_find_entry(map, &args[1]) >= 0);
            return true;
        }
        case CRS_BM_MAP_REMOVE: {
            if (nargs != 2) {
                vm_error(vm, "map remove expects a key");
                return false;
            }
            int idx = vm_map_find_entry(map, &args[1]);
            if (idx < 0) {
                *out = vm_make_option(vm, false, NULL);
            } else {
                struct crs_value val = map->entries[idx].value;
                if (idx + 1 < map->len) {
                    dmfm_memmove(&map->entries[idx], &map->entries[idx + 1],
                                 (size_t)(map->len - idx - 1) * sizeof(*map->entries));
                }
                map->len--;
                *out = vm_make_option(vm, true, &val);
            }
            return vm->error[0] == '\0';
        }
        case CRS_BM_MAP_ITER: {
            if (nargs != 1) {
                vm_error(vm, "map iter expects no arguments");
                return false;
            }
            struct crs_iterator *it = NULL;
            if (!vm_new_iterator(vm, &it)) {
                return false;
            }
            it->kind = CRS_ITER_SOURCE_MAP;
            it->map = map;
            it->elem_kind = CRS_TYPE_TUPLE;
            *out = crs_value_iterator(it);
            return true;
        }
        default:
            break;
        }
    }
    if (recv->type == CRS_VAL_ITERATOR) {
        if (recv->as.iter == NULL) {
            vm_error(vm, "invalid iterator");
            return false;
        }
        struct crs_iterator *iter = recv->as.iter;
        switch (id) {
        case CRS_BM_ITER_MAP:
        case CRS_BM_ITER_FILTER: {
            if (nargs != 2 || args[1].type != CRS_VAL_FUNCTION ||
                args[1].as.closure == NULL) {
                vm_error(vm, "iterator adapter expects a function callback");
                return false;
            }
            struct crs_iterator *it = NULL;
            if (!vm_new_iterator(vm, &it)) {
                return false;
            }
            it->kind = id == CRS_BM_ITER_MAP ? CRS_ITER_MAP : CRS_ITER_FILTER;
            it->upstream = iter;
            it->closure = args[1];
            it->has_closure = true;
            if (id == CRS_BM_ITER_MAP) {
                const struct crs_closure *cl = args[1].as.closure;
                if (cl->program == NULL || cl->function_index < 0 ||
                    cl->function_index >= cl->program->nfunctions) {
                    vm_error(vm, "invalid map callback");
                    return false;
                }
                it->elem_kind =
                    (int)cl->program->functions[cl->function_index].return_type;
            } else {
                it->elem_kind = iter->elem_kind;
            }
            *out = crs_value_iterator(it);
            return true;
        }
        case CRS_BM_ITER_TAKE:
        case CRS_BM_ITER_SKIP: {
            if (nargs != 2 || args[1].type != CRS_VAL_I32) {
                vm_error(vm, "iterator take/skip expects an i32 count");
                return false;
            }
            struct crs_iterator *it = NULL;
            if (!vm_new_iterator(vm, &it)) {
                return false;
            }
            it->kind = id == CRS_BM_ITER_TAKE ? CRS_ITER_TAKE : CRS_ITER_SKIP;
            it->upstream = iter;
            it->remaining = args[1].as.i32 < 0 ? 0 : args[1].as.i32;
            it->elem_kind = iter->elem_kind;
            *out = crs_value_iterator(it);
            return true;
        }
        case CRS_BM_ITER_FIND:
        case CRS_BM_ITER_ANY:
        case CRS_BM_ITER_ALL: {
            if (nargs != 2 || args[1].type != CRS_VAL_FUNCTION ||
                args[1].as.closure == NULL) {
                vm_error(vm, "iterator predicate expects a function callback");
                return false;
            }
            for (;;) {
                bool has = false;
                struct crs_value item = { 0 };
                if (!vm_iter_next(vm, iter, &has, &item)) {
                    return false;
                }
                if (!has) {
                    break;
                }
                struct crs_value res = { 0 };
                if (!vm_call_value(vm, &args[1], 1, &item, &res)) {
                    return false;
                }
                if (res.type != CRS_VAL_BOOL) {
                    vm_error(vm, "iterator predicate must return bool");
                    return false;
                }
                if (res.as.boolean) {
                    if (id == CRS_BM_ITER_FIND) {
                        *out = vm_make_option(vm, true, &item);
                        return vm->error[0] == '\0';
                    }
                    if (id == CRS_BM_ITER_ANY) {
                        *out = crs_value_bool(true);
                        return true;
                    }
                } else if (id == CRS_BM_ITER_ALL) {
                    *out = crs_value_bool(false);
                    return true;
                }
            }
            if (id == CRS_BM_ITER_FIND) {
                *out = vm_make_option(vm, false, NULL);
                return vm->error[0] == '\0';
            }
            *out = crs_value_bool(id == CRS_BM_ITER_ALL);
            return true;
        }
        case CRS_BM_ITER_COUNT: {
            if (nargs != 1) {
                vm_error(vm, "count expects no arguments");
                return false;
            }
            int count = 0;
            for (;;) {
                bool has = false;
                struct crs_value item = { 0 };
                if (!vm_iter_next(vm, iter, &has, &item)) {
                    return false;
                }
                if (!has) {
                    break;
                }
                count++;
            }
            *out = crs_value_i32(count);
            return true;
        }
        case CRS_BM_ITER_SUM: {
            if (nargs != 1) {
                vm_error(vm, "sum expects no arguments");
                return false;
            }
            bool is_f64 = iter->elem_kind == (int)CRS_TYPE_F64;
            int32_t isum = 0;
            double fsum = 0.0;
            bool seen = false;
            for (;;) {
                bool has = false;
                struct crs_value item = { 0 };
                if (!vm_iter_next(vm, iter, &has, &item)) {
                    return false;
                }
                if (!has) {
                    break;
                }
                if (!seen) {
                    seen = true;
                    if (item.type == CRS_VAL_F64) {
                        is_f64 = true;
                    } else if (item.type == CRS_VAL_I32) {
                        is_f64 = false;
                    } else {
                        vm_error(vm, "sum requires numeric elements");
                        return false;
                    }
                }
                if (is_f64) {
                    if (item.type != CRS_VAL_F64) {
                        vm_error(vm, "sum element type mismatch");
                        return false;
                    }
                    fsum += item.as.f64;
                } else {
                    if (item.type != CRS_VAL_I32) {
                        vm_error(vm, "sum element type mismatch");
                        return false;
                    }
                    if (!crs_value_i32_add(isum, item.as.i32, &isum)) {
                        vm_error(vm, "i32 arithmetic overflow or division by zero");
                        return false;
                    }
                }
            }
            *out = is_f64 ? crs_value_f64(fsum) : crs_value_i32(isum);
            return true;
        }
        case CRS_BM_ITER_COLLECT: {
            if (nargs != 1) {
                vm_error(vm, "collect expects no arguments");
                return false;
            }
            struct crs_seq *seq = NULL;
            if (!vm_new_seq(vm, iter->elem_kind, false, &seq)) {
                return false;
            }
            for (;;) {
                bool has = false;
                struct crs_value item = { 0 };
                if (!vm_iter_next(vm, iter, &has, &item)) {
                    return false;
                }
                if (!has) {
                    break;
                }
                if (!vm_seq_reserve(vm, seq, seq->len + 1)) {
                    return false;
                }
                seq->items[seq->len++] = item;
            }
            *out = crs_value_vec(seq);
            return true;
        }
        case CRS_BM_ITER_FOR_EACH: {
            if (nargs != 2 || args[1].type != CRS_VAL_FUNCTION ||
                args[1].as.closure == NULL) {
                vm_error(vm, "for_each expects a function callback");
                return false;
            }
            for (;;) {
                bool has = false;
                struct crs_value item = { 0 };
                if (!vm_iter_next(vm, iter, &has, &item)) {
                    return false;
                }
                if (!has) {
                    break;
                }
                struct crs_value res = { 0 };
                if (!vm_call_value(vm, &args[1], 1, &item, &res)) {
                    return false;
                }
            }
            *out = crs_value_unit();
            return true;
        }
        default:
            break;
        }
    }
    if (recv->type == CRS_VAL_RNG) {
        if (recv->as.rng == NULL) {
            vm_error(vm, "invalid random generator");
            return false;
        }
        struct crs_rng *rng = recv->as.rng;
        char err[160];
        err[0] = '\0';
        if (id == CRS_BM_RNG_RANDOM_RANGE) {
            if (nargs != 2 || args[1].type != CRS_VAL_RANGE ||
                args[1].as.range == NULL) {
                vm_error(vm, "random_range expects a range");
                return false;
            }
            struct crs_range *range = args[1].as.range;
            if (range->is_f64) {
                double v = 0.0;
                if (!crs_rng_f64_range(rng, range->start_f64, range->end_f64,
                                       range->inclusive, &v, err, sizeof(err))) {
                    vm_error(vm, err[0] != '\0' ? err : "random_range failed");
                    return false;
                }
                *out = crs_value_f64(v);
                return true;
            }
            int32_t v = 0;
            if (!crs_rng_i32_range(rng, range->start_i32, range->end_i32,
                                   range->inclusive, &v, err, sizeof(err))) {
                vm_error(vm, err[0] != '\0' ? err : "random_range failed");
                return false;
            }
            *out = crs_value_i32(v);
            return true;
        }
        if (id == CRS_BM_RNG_RANDOM) {
            if (nargs != 1) {
                vm_error(vm, "random expects no arguments");
                return false;
            }
            *out = crs_value_f64(crs_rng_f64(rng));
            return true;
        }
        if (id == CRS_BM_RNG_RANDOM_BOOL) {
            if (nargs != 2 || args[1].type != CRS_VAL_F64) {
                vm_error(vm, "random_bool expects a float probability");
                return false;
            }
            bool b = false;
            if (!crs_rng_bool(rng, args[1].as.f64, &b, err, sizeof(err))) {
                vm_error(vm, err[0] != '\0' ? err : "random_bool failed");
                return false;
            }
            *out = crs_value_bool(b);
            return true;
        }
    }
    vm_error(vm, "invalid builtin method call");
    return false;
}

static void vm_exec_step(struct crs_vm *vm)
{
    if (vm->depth <= 0) {
        vm_error(vm, "VM has no active frame");
        return;
    }
    struct crs_vm_frame *frame = &vm->frames[vm->depth - 1];
    const struct crs_function *fn = frame->fn;
    const struct crs_program *program = frame->program;
    if (frame->ip < 0 || frame->ip >= fn->code_len) {
        vm_error(vm, "instruction pointer out of range");
        return;
    }
    const struct crs_instr *ins = &fn->code[frame->ip];
    vm->line = ins->line;
    vm->col = ins->col;
    if (++vm->steps > vm->max_steps) {
        vm_error(vm, "execution step limit exceeded");
        return;
    }
    frame->ip++;

    switch (ins->op) {
    case CRS_OP_CONST:
        if (ins->a < 0 || ins->a >= program->nconstants) {
            vm_error(vm, "constant index out of range");
            break;
        }
        vm_push(vm, program->constants[ins->a]);
        break;
    case CRS_OP_UNIT:
        vm_push(vm, crs_value_unit());
        break;
    case CRS_OP_LOAD_LOCAL:
        if (frame->locals == NULL || ins->a < 0 || ins->a >= fn->nlocals) {
            vm_error(vm, "local slot out of range");
            break;
        }
        vm_push(vm, frame->locals[ins->a].value);
        break;
    case CRS_OP_STORE_LOCAL: {
        struct crs_value v = { 0 };
        if (!vm_pop(vm, &v)) {
            break;
        }
        if (frame->locals == NULL || ins->a < 0 || ins->a >= fn->nlocals) {
            vm_error(vm, "local slot out of range");
            break;
        }
        frame->locals[ins->a].value = v;
        break;
    }
    case CRS_OP_LOAD_UPVALUE:
        if (frame->upvalues == NULL || ins->a < 0 || ins->a >= fn->nupvalues ||
            frame->upvalues[ins->a] == NULL) {
            vm_error(vm, "upvalue slot out of range");
            break;
        }
        vm_push(vm, frame->upvalues[ins->a]->value);
        break;
    case CRS_OP_STORE_UPVALUE: {
        struct crs_value v = { 0 };
        if (!vm_pop(vm, &v)) {
            break;
        }
        if (frame->upvalues == NULL || ins->a < 0 || ins->a >= fn->nupvalues ||
            frame->upvalues[ins->a] == NULL) {
            vm_error(vm, "upvalue slot out of range");
            break;
        }
        struct crs_cell *cell = frame->upvalues[ins->a];
        if (cell->persistent) {
            struct crs_value promoted;
            dmfm_memset(&promoted, 0, sizeof(promoted));
            if (vm->page == NULL || !crs_host_promote(vm->host, &v, &promoted)) {
                vm_error(vm, "out of script page memory");
                break;
            }
            v = promoted;
        }
        cell->value = v;
        break;
    }
    case CRS_OP_CLOSURE: {
        if (ins->a < 0 || ins->a >= program->nfunctions) {
            vm_error(vm, "closure function index out of range");
            break;
        }
        const struct crs_function *callee = &program->functions[ins->a];
        struct crs_closure *closure =
            dmfm_arena_calloc(vm->scratch, 1, sizeof(*closure));
        if (closure == NULL) {
            vm_error(vm, "out of script scratch memory");
            break;
        }
        closure->program = program;
        closure->function_index = ins->a;
        closure->nupvalues = callee->nupvalues;
        closure->persistent = false;
        if (callee->nupvalues > 0) {
            closure->upvalues = dmfm_arena_calloc(
                vm->scratch, (size_t)callee->nupvalues, sizeof(*closure->upvalues));
            if (closure->upvalues == NULL) {
                vm_error(vm, "out of script scratch memory");
                break;
            }
            for (int i = 0; i < callee->nupvalues; i++) {
                const struct crs_upvalue_desc *desc = &callee->upvalues[i];
                if (desc->is_local) {
                    if (frame->locals == NULL || desc->index < 0 ||
                        desc->index >= fn->nlocals) {
                        vm_error(vm, "closure local capture out of range");
                        break;
                    }
                    closure->upvalues[i] = &frame->locals[desc->index];
                } else {
                    if (frame->upvalues == NULL || desc->index < 0 ||
                        desc->index >= fn->nupvalues) {
                        vm_error(vm, "closure upvalue capture out of range");
                        break;
                    }
                    closure->upvalues[i] = frame->upvalues[desc->index];
                }
            }
            if (vm->error[0] != '\0') {
                break;
            }
        }
        if (!vm_scratch_check(vm)) {
            break;
        }
        vm_push(vm, crs_value_function(closure));
        break;
    }
    case CRS_OP_POP: {
        struct crs_value tmp = { 0 };
        vm_pop(vm, &tmp);
        break;
    }
    case CRS_OP_DUP: {
        struct crs_value top = { 0 };
        if (vm_peek(vm, &top)) {
            vm_push(vm, top);
        }
        break;
    }
    case CRS_OP_ADD: {
        struct crs_value b = { 0 }, a = { 0 }, out = { 0 };
        if (!vm_pop(vm, &b) || !vm_pop(vm, &a)) {
            break;
        }
        if (a.type == CRS_VAL_STRING || b.type == CRS_VAL_STRING) {
            if (vm_concat_strings(vm, &a, &b, &out)) {
                vm_push(vm, out);
            }
        } else if (vm_binary_numeric(vm, &a, &b, ins->op, &out)) {
            vm_push(vm, out);
        }
        break;
    }
    case CRS_OP_SUB:
    case CRS_OP_MUL:
    case CRS_OP_DIV:
    case CRS_OP_MOD: {
        struct crs_value b = { 0 }, a = { 0 }, out = { 0 };
        if (!vm_pop(vm, &b) || !vm_pop(vm, &a)) {
            break;
        }
        if (vm_binary_numeric(vm, &a, &b, ins->op, &out)) {
            vm_push(vm, out);
        }
        break;
    }
    case CRS_OP_NEG: {
        struct crs_value a = { 0 }, out = { 0 };
        if (!vm_pop(vm, &a)) {
            break;
        }
        if (a.type == CRS_VAL_I32) {
            if (a.as.i32 == INT32_MIN) {
                vm_error(vm, "i32 arithmetic overflow");
                break;
            }
            out = crs_value_i32(-a.as.i32);
        } else if (a.type == CRS_VAL_F64) {
            out = crs_value_f64(-a.as.f64);
        } else {
            vm_error(vm, "unary '-' requires i32 or f64");
            break;
        }
        vm_push(vm, out);
        break;
    }
    case CRS_OP_NOT: {
        struct crs_value a = { 0 }, out = { 0 };
        if (!vm_pop(vm, &a)) {
            break;
        }
        if (a.type != CRS_VAL_BOOL) {
            vm_error(vm, "unary '!' requires bool");
            break;
        }
        out = crs_value_bool(!a.as.boolean);
        vm_push(vm, out);
        break;
    }
    case CRS_OP_TO_STRING: {
        struct crs_value v = { 0 };
        if (!vm_pop(vm, &v)) {
            break;
        }
        char *s = crs_value_to_string(vm->scratch, &v);
        if (s == NULL) {
            vm_error(vm, "out of script scratch memory");
            break;
        }
        if (!vm_scratch_check(vm)) {
            break;
        }
        vm_push(vm, crs_value_string(s));
        break;
    }
    case CRS_OP_EQ:
    case CRS_OP_NE:
    case CRS_OP_LT:
    case CRS_OP_LE:
    case CRS_OP_GT:
    case CRS_OP_GE: {
        struct crs_value b = { 0 }, a = { 0 }, out = { 0 };
        if (!vm_pop(vm, &b) || !vm_pop(vm, &a)) {
            break;
        }
        if (vm_compare(vm, &a, &b, ins->op, &out)) {
            vm_push(vm, out);
        }
        break;
    }
    case CRS_OP_MAKE_VEC:
    case CRS_OP_MAKE_ARRAY: {
        if (ins->a < 0 || ins->a > 4096) {
            vm_error(vm, "collection literal too large");
            break;
        }
        struct crs_seq *seq = NULL;
        if (!vm_new_seq(vm, ins->b, ins->op == CRS_OP_MAKE_ARRAY, &seq)) {
            break;
        }
        if (ins->a > 0 && !vm_seq_reserve(vm, seq, ins->a)) {
            break;
        }
        for (int i = ins->a - 1; i >= 0; i--) {
            if (!vm_pop(vm, &seq->items[i])) {
                break;
            }
        }
        if (vm->error[0] != '\0') {
            break;
        }
        seq->len = ins->a;
        vm_push(vm, seq->fixed ? crs_value_array(seq) : crs_value_vec(seq));
        break;
    }
    case CRS_OP_MAKE_TUPLE: {
        if (ins->a < 1 || ins->a > CRS_MAX_TYPE_ARGS) {
            vm_error(vm, "invalid tuple literal arity");
            break;
        }
        struct crs_tuple *tuple = dmfm_arena_calloc(vm->scratch, 1, sizeof(*tuple));
        if (tuple == NULL) {
            vm_error(vm, "out of script scratch memory");
            break;
        }
        tuple->len = ins->a;
        tuple->persistent = false;
        tuple->items = dmfm_arena_calloc(vm->scratch, (size_t)ins->a,
                                         sizeof(*tuple->items));
        if (tuple->items == NULL) {
            vm_error(vm, "out of script scratch memory");
            break;
        }
        for (int i = ins->a - 1; i >= 0; i--) {
            if (!vm_pop(vm, &tuple->items[i])) {
                break;
            }
        }
        if (vm->error[0] != '\0' || !vm_scratch_check(vm)) {
            break;
        }
        vm_push(vm, crs_value_tuple(tuple));
        break;
    }
    case CRS_OP_MAKE_RANGE: {
        struct crs_value end = { 0 }, start = { 0 };
        if (!vm_pop(vm, &end) || !vm_pop(vm, &start)) {
            break;
        }
        if (start.type != end.type ||
            (start.type != CRS_VAL_I32 && start.type != CRS_VAL_F64)) {
            vm_error(vm, "range bounds require matching i32 or f64 values");
            break;
        }
        struct crs_range *range = dmfm_arena_calloc(vm->scratch, 1, sizeof(*range));
        if (range == NULL) {
            vm_error(vm, "out of script scratch memory");
            break;
        }
        range->inclusive = ins->a != 0;
        range->persistent = false;
        if (start.type == CRS_VAL_I32) {
            range->is_f64 = false;
            range->start_i32 = start.as.i32;
            range->end_i32 = end.as.i32;
        } else {
            range->is_f64 = true;
            range->start_f64 = start.as.f64;
            range->end_f64 = end.as.f64;
        }
        if (!vm_scratch_check(vm)) {
            break;
        }
        vm_push(vm, crs_value_range(range));
        break;
    }
    case CRS_OP_MAKE_ENUM: {
        struct crs_value payload = crs_value_unit();
        if (ins->b != 0 && !vm_pop(vm, &payload)) {
            break;
        }
        struct crs_value en = vm_make_enum_value(vm, ins->a, ins->b != 0, &payload);
        if (vm->error[0] != '\0') {
            break;
        }
        vm_push(vm, en);
        break;
    }
    case CRS_OP_ENUM_TAG: {
        struct crs_value v = { 0 };
        if (!vm_pop(vm, &v)) {
            break;
        }
        if (v.type != CRS_VAL_ENUM || v.as.enum_val == NULL) {
            vm_error(vm, "expected Option/Result value");
            break;
        }
        vm_push(vm, crs_value_i32(v.as.enum_val->tag));
        break;
    }
    case CRS_OP_ENUM_PAYLOAD: {
        struct crs_value v = { 0 };
        if (!vm_pop(vm, &v)) {
            break;
        }
        if (v.type != CRS_VAL_ENUM || v.as.enum_val == NULL ||
            !v.as.enum_val->has_payload) {
            vm_error(vm, "enum variant has no payload");
            break;
        }
        vm_push(vm, v.as.enum_val->payload);
        break;
    }
    case CRS_OP_INDEX_GET: {
        struct crs_value idx_val = { 0 }, base = { 0 };
        if (!vm_pop(vm, &idx_val) || !vm_pop(vm, &base)) {
            break;
        }
        if (idx_val.type != CRS_VAL_I32 ||
            (base.type != CRS_VAL_VEC && base.type != CRS_VAL_ARRAY) ||
            base.as.seq == NULL) {
            vm_error(vm, "invalid indexing operation");
            break;
        }
        struct crs_seq *seq = base.as.seq;
        int idx = idx_val.as.i32;
        if (idx < 0 || idx >= seq->len) {
            vm_error(vm, "index out of bounds");
            break;
        }
        vm_push(vm, seq->items[idx]);
        break;
    }
    case CRS_OP_INDEX_SET: {
        struct crs_value val = { 0 }, idx_val = { 0 }, base = { 0 };
        if (!vm_pop(vm, &val) || !vm_pop(vm, &idx_val) || !vm_pop(vm, &base)) {
            break;
        }
        if (idx_val.type != CRS_VAL_I32 ||
            (base.type != CRS_VAL_VEC && base.type != CRS_VAL_ARRAY) ||
            base.as.seq == NULL) {
            vm_error(vm, "invalid indexed assignment");
            break;
        }
        struct crs_seq *seq = base.as.seq;
        int idx = idx_val.as.i32;
        if (idx < 0 || idx >= seq->len) {
            vm_error(vm, "index out of bounds");
            break;
        }
        if (!vm_promote_store(vm, seq->persistent, &val)) {
            break;
        }
        seq->items[idx] = val;
        break;
    }
    case CRS_OP_TUPLE_GET: {
        struct crs_value base = { 0 };
        if (!vm_pop(vm, &base)) {
            break;
        }
        if (base.type != CRS_VAL_TUPLE || base.as.tuple == NULL ||
            ins->a < 0 || ins->a >= base.as.tuple->len) {
            vm_error(vm, "invalid tuple field access");
            break;
        }
        vm_push(vm, base.as.tuple->items[ins->a]);
        break;
    }
    case CRS_OP_BUILTIN_STATIC: {
        struct crs_value out = crs_value_unit();
        if (vm_builtin_static(vm, ins->a, ins->b, &out)) {
            vm_push(vm, out);
        }
        break;
    }
    case CRS_OP_BUILTIN_CALL: {
        if (ins->b < 0 || ins->b > 8) {
            vm_error(vm, "builtin argument count invalid");
            break;
        }
        struct crs_value args[8] = { { 0 } };
        for (int i = ins->b - 1; i >= 0; i--) {
            if (!vm_pop(vm, &args[i])) {
                break;
            }
        }
        if (vm->error[0] != '\0') {
            break;
        }
        struct crs_value out = crs_value_unit();
        if (vm_builtin_call(vm, ins->a, args, ins->b, &out)) {
            vm_push(vm, out);
        }
        break;
    }
    case CRS_OP_MATCH_FAIL:
        vm_error(vm, "reached non-exhaustive match fallback");
        break;
    case CRS_OP_JUMP:
        if (ins->a < 0 || ins->a > fn->code_len) {
            vm_error(vm, "jump target out of range");
            break;
        }
        frame->ip = ins->a;
        break;
    case CRS_OP_JUMP_IF_FALSE:
    case CRS_OP_JUMP_IF_TRUE: {
        struct crs_value v = { 0 };
        if (!vm_pop(vm, &v)) {
            break;
        }
        if (v.type != CRS_VAL_BOOL) {
            vm_error(vm, "branch condition must be bool");
            break;
        }
        bool jump = ins->op == CRS_OP_JUMP_IF_FALSE ? !v.as.boolean : v.as.boolean;
        if (jump) {
            if (ins->a < 0 || ins->a > fn->code_len) {
                vm_error(vm, "jump target out of range");
                break;
            }
            frame->ip = ins->a;
        }
        break;
    }
    case CRS_OP_CALL: {
        if (ins->a < 0 || ins->a >= program->nfunctions) {
            vm_error(vm, "function index out of range");
            break;
        }
        const struct crs_function *callee = &program->functions[ins->a];
        if (ins->b != callee->nparams || ins->b < 0 || ins->b > 16) {
            vm_error(vm, "argument count mismatch");
            break;
        }
        struct crs_value argv[16] = { { 0 } };
        for (int i = ins->b - 1; i >= 0; i--) {
            if (!vm_pop(vm, &argv[i])) {
                break;
            }
        }
        if (vm->error[0] != '\0') {
            break;
        }
        if (!vm_push_frame(vm, program, callee, NULL)) {
            break;
        }
        struct crs_vm_frame *nf = &vm->frames[vm->depth - 1];
        for (int i = 0; i < callee->nparams; i++) {
            if (nf->locals != NULL && i < callee->nlocals) {
                nf->locals[i].value = argv[i];
            }
        }
        break;
    }
    case CRS_OP_CALL_VALUE: {
        if (ins->a < 0 || ins->a > 16) {
            vm_error(vm, "call argument count invalid");
            break;
        }
        struct crs_value argv[16] = { { 0 } };
        for (int i = ins->a - 1; i >= 0; i--) {
            if (!vm_pop(vm, &argv[i])) {
                break;
            }
        }
        struct crs_value callee_val = { 0 };
        if (vm->error[0] == '\0' && !vm_pop(vm, &callee_val)) {
            break;
        }
        if (vm->error[0] != '\0') {
            break;
        }
        struct crs_value out = { 0 };
        if (vm_call_value(vm, &callee_val, ins->a, argv, &out)) {
            vm_push(vm, out);
        }
        break;
    }
    case CRS_OP_HOST_CALL: {
        if (ins->b < 0 || ins->b > 8) {
            vm_error(vm, "host call argument count invalid");
            break;
        }
        struct crs_value args[8] = { { 0 } };
        for (int i = ins->b - 1; i >= 0; i--) {
            if (!vm_pop(vm, &args[i])) {
                break;
            }
        }
        if (vm->error[0] != '\0') {
            break;
        }
        struct crs_value out = crs_value_unit();
        char herr[160];
        herr[0] = '\0';
        int rc = crs_host_call(vm->host, vm->scratch, (enum crs_host_method)ins->a,
                               args, ins->b, &out, herr, sizeof(herr));
        if (rc != 0) {
            vm_error(vm, herr[0] != '\0' ? herr : "host call failed");
            break;
        }
        if (!vm_scratch_check(vm)) {
            break;
        }
        vm_push(vm, out);
        break;
    }
    case CRS_OP_RETURN: {
        struct crs_value ret = { 0 };
        if (!vm_pop(vm, &ret)) {
            break;
        }
        if (!vm_type_matches(fn->return_type, ret.type)) {
            vm_error(vm, "function returned a value of the wrong type");
            break;
        }
        vm->depth--;
        if (vm->depth == 0) {
            vm->halted = true;
            vm->nested_return = ret;
            vm->nested_return_valid = true;
            break;
        }
        if (vm->depth == vm->stop_depth) {
            vm->nested_return = ret;
            vm->nested_return_valid = true;
            break;
        }
        vm_push(vm, ret);
        break;
    }
    case CRS_OP_HALT:
        vm->halted = true;
        break;
    default:
        vm_error(vm, "unknown bytecode opcode");
        break;
    }
}

static int vm_run_loop(struct crs_vm *vm, struct crs_vm_result *result)
{
    while (vm->depth > 0 && !vm->halted && vm->error[0] == '\0') {
        vm_exec_step(vm);
    }
    result->ok = vm->error[0] == '\0';
    result->steps = vm->steps;
    result->line = vm->line;
    result->col = vm->col;
    snprintf(result->error, sizeof(result->error), "%s", vm->error);
    return result->ok ? 0 : -1;
}

static void vm_init(struct crs_vm *vm, struct crs_host *host,
                    struct dmfm_arena *scratch, struct dmfm_arena *page,
                    int max_steps)
{
    dmfm_memset(vm, 0, sizeof(*vm));
    vm->host = host;
    vm->scratch = scratch;
    vm->page = page;
    vm->max_steps = max_steps > 0 ? max_steps : CRS_VM_DEFAULT_STEPS;
    vm->stop_depth = -1;
}

int crs_vm_execute(const struct crs_program *program, struct crs_host *host,
                   struct dmfm_arena *scratch, struct dmfm_arena *page, int max_steps,
                   struct crs_vm_result *result)
{
    if (result != NULL) {
        dmfm_memset(result, 0, sizeof(*result));
    }
    if (program == NULL || host == NULL || scratch == NULL || result == NULL) {
        return -1;
    }
    struct crs_vm vm;
    vm_init(&vm, host, scratch, page, max_steps);
    if (!vm_push_frame(&vm, program, &program->main_func, NULL)) {
        result->ok = false;
        result->line = vm.line;
        result->col = vm.col;
        snprintf(result->error, sizeof(result->error), "%s", vm.error);
        return -1;
    }
    return vm_run_loop(&vm, result);
}

int crs_vm_call_closure(const struct crs_closure *closure, struct crs_host *host,
                        struct dmfm_arena *scratch, struct dmfm_arena *page,
                        int max_steps, struct crs_vm_result *result)
{
    if (result != NULL) {
        dmfm_memset(result, 0, sizeof(*result));
    }
    if (closure == NULL || closure->program == NULL || host == NULL ||
        scratch == NULL || result == NULL) {
        return -1;
    }
    if (closure->function_index < 0 ||
        closure->function_index >= closure->program->nfunctions) {
        snprintf(result->error, sizeof(result->error), "invalid callback function");
        return -1;
    }
    const struct crs_function *fn = &closure->program->functions[closure->function_index];
    if (fn->nparams != 0) {
        snprintf(result->error, sizeof(result->error),
                 "event callbacks must take no arguments");
        return -1;
    }
    struct crs_vm vm;
    vm_init(&vm, host, scratch, page, max_steps);
    if (!vm_push_frame(&vm, closure->program, fn, closure->upvalues)) {
        result->ok = false;
        snprintf(result->error, sizeof(result->error), "%s", vm.error);
        return -1;
    }
    return vm_run_loop(&vm, result);
}
