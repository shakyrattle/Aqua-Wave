#include "vistheme.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CODE   12000
#define MAX_SLOTS  512
#define MAX_NAMES  400
#define MAX_LETS   256
#define MAX_FNS    48
#define MAX_PARAMS 6
#define MAX_TABLES 24
#define MAX_TABLE_NUMBERS 1024
#define MAX_VALUES 64
#define STACK      160   /* numbers in the middle of being worked out */
#define NAME_LEN   24
#define LINE_MAX_  1024
#define NESTING    40

/* ---- Pieces ------------------------------------------------------------------------------------------ */

typedef enum {
    OP_NUM, OP_SLOT, OP_PARAM, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_NEG, OP_NOT, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_EQ, OP_NE, OP_AND, OP_OR, OP_BUILTIN, OP_CALL, OP_TABLE, OP_HEIGHT, OP_ALIVE, OP_BUSY, OP_END
} Op;

typedef struct {
    uint8_t  op, argc;
    uint16_t arg;
    float    num;
} Ins;

typedef enum {
    F_SIN, F_COS, F_ABS, F_FLOOR, F_CEIL, F_ROUND, F_FRAC, F_SQRT, F_EXP, F_MIN, F_MAX, F_CLAMP, F_MIX, F_SMOOTH,
    F_POW, F_ATAN2, F_IF, F_HASH, F_BAND, F_WAVE, F_RAND, F_COUNT
} Fn;

static const struct {
    const char *name;
    uint8_t     least, most;
} k_fns[F_COUNT] = {
    [F_SIN] = { "sin", 1, 1 },     [F_COS] = { "cos", 1, 1 },     [F_ABS] = { "abs", 1, 1 },
    [F_FLOOR] = { "floor", 1, 1 }, [F_CEIL] = { "ceil", 1, 1 },   [F_ROUND] = { "round", 1, 1 },
    [F_FRAC] = { "frac", 1, 1 },   [F_SQRT] = { "sqrt", 1, 1 },   [F_EXP] = { "exp", 1, 1 },
    [F_MIN] = { "min", 2, 2 },     [F_MAX] = { "max", 2, 2 },     [F_CLAMP] = { "clamp", 3, 3 },
    [F_MIX] = { "mix", 3, 3 },     [F_SMOOTH] = { "smooth", 3, 3 }, [F_POW] = { "pow", 2, 2 },
    [F_ATAN2] = { "atan2", 2, 2 }, [F_IF] = { "if", 3, 3 },       [F_HASH] = { "hash", 1, 3 },
    [F_BAND] = { "band", 1, 1 },   [F_WAVE] = { "wave", 1, 1 },   [F_RAND] = { "rand", 0, 0 },
};

/* The words every formula knows, in slots 0 and up. */
enum {
    S_T, S_LEVEL, S_BASS, S_BEAT, S_ONBEAT, S_PLAYING, S_ANIM, S_DARK, S_COVER, S_LYRICS, S_LINE, S_LINETIME, S_NEWSONG,
    S_SECONDS, S_LENGTH, S_PROGRESS, S_UPCOMING, S_PI, S_I, S_N, S_AGE, S_LIFE, S_U, S_K, S_R1, S_R2, S_R3, S_R4, S_BUILTIN
};
static const char *const k_words[S_BUILTIN] = {
    "t", "level", "bass", "beat", "onbeat", "playing", "anim", "dark", "cover", "lyrics", "line", "linetime", "newsong",
    "seconds", "length", "progress", "upcoming", "pi", "i", "n", "age", "life", "u", "k", "r1", "r2", "r3", "r4"
};

typedef struct {
    char    name[NAME_LEN];
    int16_t section;  /* -1: known everywhere; a layer or particle section's number otherwise */
    int16_t slot;
} Name;

typedef struct {
    char    name[NAME_LEN];
    char    params[MAX_PARAMS][NAME_LEN];
    uint8_t param_count;
    int     code, depth;
} Function;

typedef struct {
    char name[NAME_LEN];
    int  first, count;
} Table;

typedef struct {
    int slot, code;
} Let;

typedef struct {
    int  slot, code;
    bool adds;       /* += */
} Value;

typedef struct {
    char name[NAME_LEN];
    int  section;
    int  max, from;
    int  spawn, life, pop, clear;        /* code, or -1 */
    int  keep_count;
    int  keep_slot[VT_KEEP_MAX], keep_code[VT_KEEP_MAX];
    int  let_first, let_count;
    int  alive;
    unsigned born;
} Set;

typedef struct {
    bool  alive;
    uint8_t set;
    float age, life, k, r[4], keep[VT_KEEP_MAX];
} Particle;

struct VisTheme {
    char      name[VT_NAME_MAX];
    char      preview[64];
    int       light;
    VtPicture pictures[VT_PICTURES];
    int       picture_count;
    VtLayer   layers[VT_LAYERS];
    int       layer_section[VT_LAYERS];
    int       layer_count;
    Set       sets[VT_SETS];
    int       set_count;
    Value     values[MAX_VALUES];
    int       value_count;
    Let       lets[MAX_LETS];
    int       let_count;
    Function  fns[MAX_FNS];
    int       fn_count;
    Table     tables[MAX_TABLES];
    int       table_count;
    float     numbers[MAX_TABLE_NUMBERS];
    int       number_count;
    Ins       code[MAX_CODE];
    int       code_count;
    Name      names[MAX_NAMES];
    int       name_count;
    int       slot_count;

    float     slots[MAX_SLOTS];
    Particle  particles[VT_PARTICLES];
    uint32_t  seed;
    uint32_t  drawn_seed;   /* where the random numbers stood when this step was first drawn */
    bool      drawn;
    int       fuel;
    bool      heavy;
    const VtMusic *music;     /* during a step or a frame */
    /* Where vistheme_next is. */
    int       at_layer, at_particle, at_copy, copies;
    bool      loaded;         /* the particle at at_particle is in the slots */
};

/* ---- Working formulas out ------------------------------------------------------------------------------ */

static int to_int(float v)
{
    return v >= 1e9f ? 1000000000 : (v <= -1e9f ? -1000000000 : (v == v ? (int)v : 0));
}

static float tidy(float v)
{
    return v != v ? 0.0f : (v > 1e7f ? 1e7f : (v < -1e7f ? -1e7f : v));
}

static float random01(VisTheme *t)
{
    uint32_t x = t->seed ? t->seed : 0x2545F491u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    t->seed = x;
    return (float)(x & 0xFFFFFF) / (float)0x1000000;
}

/* The same number (0..1) every time for the same place: for patterns and maps. */
static float hash01(int x, int y, int salt)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

static float along(const float *v, int count, float pos)
{
    if (!v || count <= 0)
        return 0.0f;
    if (!(pos > 0.0f))
        return v[0];
    if (pos >= 1.0f)
        return v[count - 1];
    float f = pos * (float)(count - 1);
    int k = (int)f;
    return v[k] + (v[k + 1 < count ? k + 1 : k] - v[k]) * (f - (float)k);
}

static float mod_of(float a, float b)
{
    if (b == 0.0f)
        return 0.0f;
    float r = fmodf(a, b);
    return r != 0.0f && (r < 0.0f) != (b < 0.0f) ? r + b : r;
}

static float call_builtin(VisTheme *t, Fn fn, const float *a, int argc)
{
    switch (fn) {
    case F_SIN:    return sinf(a[0]);
    case F_COS:    return cosf(a[0]);
    case F_ABS:    return fabsf(a[0]);
    case F_FLOOR:  return floorf(a[0]);
    case F_CEIL:   return ceilf(a[0]);
    case F_ROUND:  return roundf(a[0]);
    case F_FRAC:   return a[0] - floorf(a[0]);
    case F_SQRT:   return a[0] > 0.0f ? sqrtf(a[0]) : 0.0f;
    case F_EXP:    return expf(a[0] < 16.0f ? a[0] : 16.0f);
    case F_MIN:    return a[0] < a[1] ? a[0] : a[1];
    case F_MAX:    return a[0] > a[1] ? a[0] : a[1];
    case F_CLAMP:  return a[0] < a[1] ? a[1] : (a[0] > a[2] ? a[2] : a[0]);
    case F_MIX:    return a[0] + (a[1] - a[0]) * a[2];
    case F_SMOOTH: {
        float x = a[1] == a[0] ? (a[2] >= a[0] ? 1.0f : 0.0f) : (a[2] - a[0]) / (a[1] - a[0]);
        x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
        return x * x * (3.0f - 2.0f * x);
    }
    case F_POW:    return tidy(powf(a[0], a[1]));
    case F_ATAN2:  return atan2f(a[0], a[1]);
    case F_IF:     return a[0] != 0.0f ? a[1] : a[2];
    case F_HASH:   return hash01(to_int(floorf(a[0])), argc > 1 ? to_int(floorf(a[1])) : 0, argc > 2 ? to_int(floorf(a[2])) : 0);
    case F_BAND:   return t->music ? along(t->music->bands, t->music->band_count, a[0]) : 0.0f;
    case F_WAVE:   return t->music ? along(t->music->wave, t->music->wave_count, a[0]) : 0.0f;
    case F_RAND:   return random01(t);
    default:       return 0.0f;
    }
}

/* Is a particle of this set about already, with `value` as the first thing it keeps? */
static bool set_busy(const VisTheme *t, int set, float value)
{
    for (int i = 0; i < VT_PARTICLES; i++)
        if (t->particles[i].alive && t->particles[i].set == set && t->particles[i].keep[0] == value)
            return true;
    return false;
}

/* Runs code from `at`, its numbers on the stack from `sp` up (checked to fit when it was made). */
static float run(VisTheme *t, int at, float *stack, int sp, const float *params)
{
    int base = sp;
    for (const Ins *in = &t->code[at];; in++) {
        if (--t->fuel < 0) {
            t->heavy = true;
            return 0.0f;
        }
        float *top = sp > 0 ? &stack[sp - 1] : stack;
        switch ((Op)in->op) {
        case OP_NUM:   stack[sp++] = in->num; break;
        case OP_SLOT:  stack[sp++] = t->slots[in->arg]; break;
        case OP_PARAM: stack[sp++] = params[in->arg]; break;
        case OP_ADD:   top[-1] += top[0]; sp--; break;
        case OP_SUB:   top[-1] -= top[0]; sp--; break;
        case OP_MUL:   top[-1] *= top[0]; sp--; break;
        case OP_DIV:   top[-1] = top[0] != 0.0f ? top[-1] / top[0] : 0.0f; sp--; break;
        case OP_MOD:   top[-1] = mod_of(top[-1], top[0]); sp--; break;
        case OP_NEG:   top[0] = -top[0]; break;
        case OP_NOT:   top[0] = top[0] == 0.0f; break;
        case OP_LT:    top[-1] = top[-1] < top[0]; sp--; break;
        case OP_LE:    top[-1] = top[-1] <= top[0]; sp--; break;
        case OP_GT:    top[-1] = top[-1] > top[0]; sp--; break;
        case OP_GE:    top[-1] = top[-1] >= top[0]; sp--; break;
        case OP_EQ:    top[-1] = top[-1] == top[0]; sp--; break;
        case OP_NE:    top[-1] = top[-1] != top[0]; sp--; break;
        case OP_AND:   top[-1] = top[-1] != 0.0f && top[0] != 0.0f; sp--; break;
        case OP_OR:    top[-1] = top[-1] != 0.0f || top[0] != 0.0f; sp--; break;
        case OP_BUILTIN:
            sp -= in->argc;
            stack[sp] = call_builtin(t, (Fn)in->arg, &stack[sp], in->argc);
            sp++;
            break;
        case OP_CALL:
            sp -= in->argc;
            stack[sp] = run(t, t->fns[in->arg].code, stack, sp + in->argc, &stack[sp]);
            sp++;
            break;
        case OP_TABLE: {
            const Table *tb = &t->tables[in->arg];
            int k = to_int(floorf(top[0])) % tb->count;
            top[0] = t->numbers[tb->first + (k < 0 ? k + tb->count : k)];
            break;
        }
        case OP_HEIGHT: stack[sp++] = t->layers[in->arg].height; break;
        case OP_ALIVE:  stack[sp++] = (float)t->sets[in->arg].alive; break;
        case OP_BUSY:
            t->fuel -= VT_PARTICLES / 4;
            top[0] = set_busy(t, in->arg, top[0]);
            break;
        case OP_END:
        default:
            return sp > base ? tidy(stack[sp - 1]) : 0.0f;
        }
    }
}

static float eval(VisTheme *t, int code, float fallback)
{
    if (code < 0)
        return fallback;
    float stack[STACK];
    return run(t, code, stack, 0, NULL);
}

/* ---- Reading formulas ------------------------------------------------------------------------------------ */

typedef struct {
    VisTheme   *t;
    char       *error;
    size_t      error_size;
    int         line;
    int         format;
    bool        failed;
    /* The formula being read. */
    const char *p;
    int         section, set_scope, from_scope;  /* whose names it can use (-1: none) */
    const Function *fn;
    int         depth, max_depth, nesting;
} Reader;

static void fail(Reader *r, const char *format, ...)
{
    if (r->failed)
        return;
    r->failed = true;
    if (!r->error || r->error_size == 0)
        return;
    int n = r->line > 0 ? snprintf(r->error, r->error_size, "Line %d: ", r->line) : 0;
    va_list args;
    va_start(args, format);
    if (n >= 0 && (size_t)n < r->error_size)
        vsnprintf(r->error + n, r->error_size - (size_t)n, format, args);
    va_end(args);
}

static void emit(Reader *r, Op op, int arg, int argc, float num, int change)
{
    VisTheme *t = r->t;
    if (r->failed)
        return;
    if (t->code_count >= MAX_CODE - 1) {
        fail(r, "the theme has too many formulas");
        return;
    }
    t->code[t->code_count++] = (Ins){ (uint8_t)op, (uint8_t)argc, (uint16_t)arg, num };
    r->depth += change;
    if (r->depth > r->max_depth)
        r->max_depth = r->depth;
    if (r->max_depth > STACK - 8)
        fail(r, "this formula is too complicated");
}

/* Sums of plain numbers are worked out now rather than every frame. */
static void emit_two(Reader *r, Op op)
{
    VisTheme *t = r->t;
    if (!r->failed && t->code_count >= 2 && t->code[t->code_count - 1].op == OP_NUM && t->code[t->code_count - 2].op == OP_NUM &&
        op >= OP_ADD && op <= OP_MUL) {
        float b = t->code[t->code_count - 1].num, *a = &t->code[t->code_count - 2].num;
        *a = op == OP_ADD ? *a + b : (op == OP_SUB ? *a - b : *a * b);
        t->code_count--;
        r->depth--;
        return;
    }
    emit(r, op, 0, 0, 0.0f, -1);
}

static void skip_space(Reader *r)
{
    while (*r->p == ' ' || *r->p == '\t')
        r->p++;
}

static bool take(Reader *r, const char *s)
{
    skip_space(r);
    size_t n = strlen(s);
    if (strncmp(r->p, s, n) != 0)
        return false;
    r->p += n;
    return true;
}

static bool name_char(char c, bool first)
{
    return isalpha((unsigned char)c) || c == '_' || (!first && isdigit((unsigned char)c));
}

static bool take_name(Reader *r, char out[NAME_LEN])
{
    skip_space(r);
    if (!name_char(*r->p, true))
        return false;
    size_t n = 0;
    while (name_char(*r->p, n == 0) || (*r->p == '.' && n == 4 && memcmp(out, "from", 4) == 0)) {
        if (n + 1 >= NAME_LEN) {
            fail(r, "names can have at most %d letters", NAME_LEN - 1);
            return false;
        }
        out[n++] = *r->p++;
    }
    out[n] = '\0';
    return true;
}

static int find_name(const VisTheme *t, const char *name, int section)
{
    for (int i = 0; i < t->name_count; i++)
        if (t->names[i].section == section && strcmp(t->names[i].name, name) == 0)
            return t->names[i].slot;
    return -1;
}

static int find_set(const VisTheme *t, const char *name)
{
    for (int i = 0; i < t->set_count; i++)
        if (strcmp(t->sets[i].name, name) == 0)
            return i;
    return -1;
}

static void read_or(Reader *r);

/* The arguments after a name and "(", up to ")". Returns how many. */
static int read_args(Reader *r)
{
    int count = 0;
    if (take(r, ")"))
        return 0;
    do {
        read_or(r);
        count++;
    } while (!r->failed && count < 16 && take(r, ","));
    if (!take(r, ")"))
        fail(r, "a ) is missing");
    return count;
}

static void read_call(Reader *r, const char *name)
{
    VisTheme *t = r->t;
    char what[NAME_LEN];
    if (strcmp(name, "height") == 0 || strcmp(name, "alive") == 0 || strcmp(name, "busy") == 0) {
        if (!take_name(r, what)) {
            fail(r, "%s() needs a name", name);
            return;
        }
        if (name[0] == 'h') {
            for (int i = 0; i < t->layer_count; i++)
                if (t->layers[i].name[0] && strcmp(t->layers[i].name, what) == 0) {
                    emit(r, OP_HEIGHT, i, 0, 0.0f, 1);
                    if (!take(r, ")"))
                        fail(r, "a ) is missing");
                    return;
                }
            fail(r, "there is no layer called %s", what);
            return;
        }
        int set = find_set(t, what);
        if (set < 0) {
            fail(r, "there are no particles called %s", what);
            return;
        }
        if (name[0] == 'a') {
            emit(r, OP_ALIVE, set, 0, 0.0f, 1);
        } else {
            if (!take(r, ",")) {
                fail(r, "busy() needs a name and a number");
                return;
            }
            read_or(r);
            emit(r, OP_BUSY, set, 0, 0.0f, 0);
        }
        if (!take(r, ")"))
            fail(r, "a ) is missing");
        return;
    }
    int argc = read_args(r);
    if (r->failed)
        return;
    for (int i = 0; i < F_COUNT; i++) {
        if (strcmp(name, k_fns[i].name) != 0)
            continue;
        if (argc < k_fns[i].least || argc > k_fns[i].most)
            fail(r, "%s() needs %d number%s", name, k_fns[i].least, k_fns[i].least == 1 ? "" : "s");
        emit(r, OP_BUILTIN, i, argc, 0.0f, 1 - argc);
        return;
    }
    for (int i = 0; i < t->fn_count; i++) {
        const Function *fn = &t->fns[i];
        if (strcmp(name, fn->name) != 0 || fn == r->fn)
            continue;
        if (argc != fn->param_count)
            fail(r, "%s() needs %d number%s", name, fn->param_count, fn->param_count == 1 ? "" : "s");
        /* What the function itself needs comes on top of this formula's. */
        if (r->depth + fn->depth > r->max_depth)
            r->max_depth = r->depth + fn->depth;
        emit(r, OP_CALL, i, argc, 0.0f, 1 - argc);
        return;
    }
    for (int i = 0; i < t->table_count; i++) {
        if (strcmp(name, t->tables[i].name) != 0)
            continue;
        if (argc != 1)
            fail(r, "%s() needs 1 number", name);
        emit(r, OP_TABLE, i, 0, 0.0f, 0);
        return;
    }
    fail(r, "%s() isn't known here", name);
}

static void read_atom(Reader *r)
{
    if (r->failed)
        return;
    if (++r->nesting > NESTING) {
        fail(r, "this formula is too complicated");
        return;
    }
    skip_space(r);
    char name[NAME_LEN];
    if (take(r, "(")) {
        read_or(r);
        if (!take(r, ")"))
            fail(r, "a ) is missing");
    } else if (take(r, "-")) {
        read_atom(r);
        if (!r->failed && r->t->code[r->t->code_count - 1].op == OP_NUM)
            r->t->code[r->t->code_count - 1].num *= -1.0f;
        else
            emit(r, OP_NEG, 0, 0, 0.0f, 0);
    } else if (*r->p == '!' && r->p[1] != '=') {
        r->p++;
        read_atom(r);
        emit(r, OP_NOT, 0, 0, 0.0f, 0);
    } else if (isdigit((unsigned char)*r->p) || (*r->p == '.' && isdigit((unsigned char)r->p[1]))) {
        /* Read by hand: strtof would also take "1e5", "0x10" and the computer's own decimal comma. */
        float v = 0.0f, place = 0.1f;
        while (isdigit((unsigned char)*r->p))
            v = v * 10.0f + (float)(*r->p++ - '0');
        if (*r->p == '.') {
            r->p++;
            while (isdigit((unsigned char)*r->p)) {
                v += (float)(*r->p++ - '0') * place;
                place *= 0.1f;
            }
        }
        emit(r, OP_NUM, 0, 0, tidy(v), 1);
    } else if (take_name(r, name)) {
        if (take(r, "(")) {
            read_call(r, name);
        } else {
            int slot = -1;
            for (int i = 0; r->fn && i < r->fn->param_count; i++)
                if (strcmp(name, r->fn->params[i]) == 0) {
                    emit(r, OP_PARAM, i, 0, 0.0f, 1);
                    slot = -2;
                    break;
                }
            if (slot == -1) {
                if (strncmp(name, "from.", 5) == 0)
                    slot = r->from_scope >= 0 ? find_name(r->t, name + 5, r->from_scope) : -1;
                else {
                    if (r->section >= 0)
                        slot = find_name(r->t, name, r->section);
                    if (slot < 0 && r->set_scope >= 0)
                        slot = find_name(r->t, name, r->set_scope);
                    if (slot < 0)
                        slot = find_name(r->t, name, -1);
                }
                if (slot < 0)
                    fail(r, "%s isn't known here", name);
                emit(r, OP_SLOT, slot, 0, 0.0f, 1);
            }
        }
    } else if (*r->p) {
        fail(r, "\"%.12s\" isn't a formula", r->p);
    } else {
        fail(r, "a number is missing at the end");
    }
    r->nesting--;
}

static void read_times(Reader *r)
{
    read_atom(r);
    while (!r->failed) {
        Op op = take(r, "*") ? OP_MUL : (take(r, "/") ? OP_DIV : (take(r, "%") ? OP_MOD : OP_END));
        if (op == OP_END)
            return;
        read_atom(r);
        emit_two(r, op);
    }
}

static void read_plus(Reader *r)
{
    read_times(r);
    while (!r->failed) {
        Op op = take(r, "+") ? OP_ADD : (take(r, "-") ? OP_SUB : OP_END);
        if (op == OP_END)
            return;
        read_times(r);
        emit_two(r, op);
    }
}

static void read_compare(Reader *r)
{
    read_plus(r);
    while (!r->failed) {
        Op op = take(r, "<=") ? OP_LE : take(r, ">=") ? OP_GE : take(r, "==") ? OP_EQ : take(r, "!=") ? OP_NE
              : take(r, "<") ? OP_LT : take(r, ">") ? OP_GT : OP_END;
        if (op == OP_END)
            return;
        read_plus(r);
        emit(r, op, 0, 0, 0.0f, -1);
    }
}

static void read_and(Reader *r)
{
    read_compare(r);
    while (!r->failed && take(r, "&&")) {
        read_compare(r);
        emit(r, OP_AND, 0, 0, 0.0f, -1);
    }
}

static void read_or(Reader *r)
{
    if (++r->nesting > NESTING) {
        fail(r, "this formula is too complicated");
        return;
    }
    read_and(r);
    while (!r->failed && take(r, "||")) {
        read_and(r);
        emit(r, OP_OR, 0, 0, 0.0f, -1);
    }
    r->nesting--;
}

/* One formula at r->p; leaves r->p after it. Returns where its code starts. */
static int read_formula(Reader *r)
{
    int start = r->t->code_count;
    r->depth = r->max_depth = r->nesting = 0;
    read_or(r);
    emit(r, OP_END, 0, 0, 0.0f, 0);
    return start;
}

/* A line's value that is one formula. */
static int whole_formula(Reader *r, const char *text)
{
    r->p = text;
    int code = read_formula(r);
    skip_space(r);
    if (!r->failed && *r->p)
        fail(r, "\"%.12s\" wasn't expected", r->p);
    return code;
}

/* ---- Reading the file -------------------------------------------------------------------------------------- */

typedef enum {
    SEC_NONE, SEC_THEME, SEC_PICTURES, SEC_VALUES, SEC_FUNCTIONS, SEC_TABLES, SEC_PARTICLES, SEC_LAYER
} SectionKind;

static const struct {
    const char *word;
    SectionKind kind;
    VtLayerType layer;
} k_sections[] = {
    { "theme", SEC_THEME, 0 }, { "pictures", SEC_PICTURES, 0 }, { "values", SEC_VALUES, 0 },
    { "functions", SEC_FUNCTIONS, 0 }, { "tables", SEC_TABLES, 0 }, { "particles", SEC_PARTICLES, 0 },
    { "gradient", SEC_LAYER, VT_GRADIENT }, { "box", SEC_LAYER, VT_BOX }, { "circle", SEC_LAYER, VT_CIRCLE },
    { "line", SEC_LAYER, VT_LINE }, { "picture", SEC_LAYER, VT_PICTURE }, { "cover", SEC_LAYER, VT_COVER },
    { "text", SEC_LAYER, VT_TEXT }, { "lyric", SEC_LAYER, VT_LYRIC }, { "song", SEC_LAYER, VT_SONG },
};

static const struct {
    const char *word;
    VtProp      prop;
} k_props[] = {
    { "x", VP_X }, { "y", VP_Y }, { "w", VP_W }, { "h", VP_H }, { "x2", VP_X2 }, { "y2", VP_Y2 }, { "radius", VP_RADIUS },
    { "angle", VP_ANGLE }, { "alpha", VP_ALPHA }, { "flip", VP_FLIP }, { "tint", VP_TINT }, { "pick", VP_PICK },
    { "size", VP_SIZE }, { "min", VP_MIN }, { "lines", VP_LINES }, { "artist_size", VP_ARTIST_SIZE },
    { "artist_min", VP_ARTIST_MIN }, { "lyric_size", VP_LYRIC_SIZE }, { "lyric_min", VP_LYRIC_MIN },
    { "lyric_lines", VP_LYRIC_LINES }, { "gap", VP_GAP }, { "which", VP_WHICH },
    { "depth", VP_DEPTH }, /* since format 2 */
};

static const char *const k_builtins[VT_BUILTIN_COUNT] = { "glow", "flare", "smoke", "bubble", "heart", "spark" };

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1]))
        s[--n] = '\0';
    return s;
}

/* The next line (a \ at its end goes on with the one after), without comments. False at the end. */
static bool next_line(const char **text, int *number, int *started, char *out, size_t size, bool *too_long)
{
    size_t n = 0;
    *too_long = false;
    if (!**text)
        return false;
    *started = *number + 1;
    for (;;) {
        const char *end = strchr(*text, '\n');
        size_t len = end ? (size_t)(end - *text) : strlen(*text);
        const char *line = *text;
        *text += len + (end ? 1 : 0);
        (*number)++;
        while (len > 0 && isspace((unsigned char)line[len - 1]))
            len--;
        bool more = len > 0 && line[len - 1] == '\\';
        if (more)
            len--;
        if (n + len + 1 >= size) {
            *too_long = true;
            len = size - n - 1;
        }
        memcpy(out + n, line, len);
        n += len;
        if (!more || !**text)
            break;
    }
    out[n] = '\0';
    char *start = trim(out);
    memmove(out, start, strlen(start) + 1);
    if (out[0] == '#' || out[0] == ';')
        out[0] = '\0';
    return true;
}

static bool known_everywhere(const VisTheme *t, const char *name)
{
    if (find_name(t, name, -1) >= 0)
        return true;
    for (int i = 0; i < F_COUNT; i++)
        if (strcmp(name, k_fns[i].name) == 0)
            return true;
    for (int i = 0; i < t->fn_count; i++)
        if (strcmp(name, t->fns[i].name) == 0)
            return true;
    for (int i = 0; i < t->table_count; i++)
        if (strcmp(name, t->tables[i].name) == 0)
            return true;
    return strcmp(name, "height") == 0 || strcmp(name, "alive") == 0 || strcmp(name, "busy") == 0;
}

/* A new name for a number, and its slot (-1 if it can't be). */
static int add_name(Reader *r, const char *name, int section)
{
    VisTheme *t = r->t;
    if (known_everywhere(t, name) || find_name(t, name, section) >= 0) {
        fail(r, "the name %s is taken", name);
        return -1;
    }
    if (t->name_count >= MAX_NAMES || t->slot_count >= MAX_SLOTS) {
        fail(r, "the theme has too many names");
        return -1;
    }
    Name *n = &t->names[t->name_count++];
    snprintf(n->name, sizeof n->name, "%s", name);
    n->section = (int16_t)section;
    n->slot = (int16_t)t->slot_count++;
    return n->slot;
}

/* The word a text is, nothing after it. */
static bool plain_name(const char *s, char out[NAME_LEN])
{
    size_t n = 0;
    for (; s[n]; n++) {
        if (!name_char(s[n], n == 0) || n + 1 >= NAME_LEN)
            return false;
        out[n] = s[n];
    }
    out[n] = '\0';
    return n > 0;
}

/* File names stay in the theme's folder. */
static bool safe_file(const char *s)
{
    return s[0] && s[0] != '.' && strlen(s) < 64 && !strpbrk(s, "/\\:");
}

static bool read_onoff(Reader *r, const char *value)
{
    if (strcmp(value, "on") == 0 || strcmp(value, "yes") == 0)
        return true;
    if (strcmp(value, "off") != 0 && strcmp(value, "no") != 0)
        fail(r, "\"%.12s\" should be on or off", value);
    return false;
}

static bool hex_byte(const char *s, uint8_t *out)
{
    int v = 0;
    for (int i = 0; i < 2; i++) {
        int c = tolower((unsigned char)s[i]);
        if (!isxdigit(c))
            return false;
        v = v * 16 + (isdigit(c) ? c - '0' : c - 'a' + 10);
    }
    *out = (uint8_t)v;
    return true;
}

static bool read_color(const char *s, VtColor *c)
{
    static const struct {
        const char *name;
        VtColor     color;
    } k_named[] = {
        { "white", { VC_RGBA, 255, 255, 255, 255 } }, { "black", { VC_RGBA, 0, 0, 0, 255 } },
        { "clear", { VC_RGBA, 255, 255, 255, 0 } }, { "accent", { VC_ACCENT, 0, 0, 0, 255 } },
        { "accent-light", { VC_ACCENT_LIGHT, 0, 0, 0, 255 } }, { "cover1", { VC_COVER1, 0, 0, 0, 255 } },
        { "cover2", { VC_COVER2, 0, 0, 0, 255 } }, { "cover3", { VC_COVER3, 0, 0, 0, 255 } },
    };
    for (size_t i = 0; i < sizeof k_named / sizeof k_named[0]; i++)
        if (strcmp(s, k_named[i].name) == 0) {
            *c = k_named[i].color;
            return true;
        }
    size_t n = strlen(s);
    *c = (VtColor){ VC_RGBA, 0, 0, 0, 255 };
    return s[0] == '#' && (n == 7 || n == 9) && hex_byte(s + 1, &c->r) && hex_byte(s + 3, &c->g) &&
           hex_byte(s + 5, &c->b) && (n == 7 || hex_byte(s + 7, &c->a));
}

/* "#FFFFFF, #FF8800 / #202020": lists for the light and the dark look, or one for both. */
static void read_colors(Reader *r, char *value, VtColors *out)
{
    char *dark = strchr(value, '/');
    if (dark)
        *dark++ = '\0';
    for (int look = 0; look < 2; look++) {
        char *list = look == 0 ? value : dark;
        if (!list) {
            out->count[1] = out->count[0];
            memcpy(out->c[1], out->c[0], sizeof out->c[1]);
            return;
        }
        out->count[look] = 0;
        while (list && !r->failed) {
            char *next = strchr(list, ',');
            if (next)
                *next++ = '\0';
            char *word = trim(list);
            if (out->count[look] >= VT_COLORS)
                fail(r, "at most %d colours fit here", VT_COLORS);
            else if (!read_color(word, &out->c[look][out->count[look]]))
                fail(r, "\"%.16s\" isn't a colour (write #RRGGBB)", word);
            else
                out->count[look]++;
            list = next;
        }
    }
}

static int choice(Reader *r, const char *value, const char *const *words, int count)
{
    for (int i = 0; i < count; i++)
        if (strcmp(value, words[i]) == 0)
            return i;
    char all[80] = "";
    for (int i = 0; i < count; i++) {
        size_t n = strlen(all);
        snprintf(all + n, sizeof all - n, "%s%s", i ? ", " : "", words[i]);
    }
    fail(r, "\"%.12s\" should be one of %s", value, all);
    return 0;
}

static void plain_colors(VtColors *c, uint8_t shade, uint8_t alpha)
{
    for (int look = 0; look < 2; look++) {
        c->count[look] = 1;
        c->c[look][0] = (VtColor){ VC_RGBA, shade, shade, shade, alpha };
    }
}

static void new_layer(VisTheme *t, VtLayerType type, const char *name, int section)
{
    VtLayer *l = &t->layers[t->layer_count];
    memset(l, 0, sizeof *l);
    l->type = (uint8_t)type;
    l->each = -1;
    l->picture = -1 - VT_BUILTIN_GLOW;
    l->shadow = l->lyric = true;
    l->count = l->show = -1;
    for (int i = 0; i < VP_COUNT; i++)
        l->code[i] = -1;
    plain_colors(&l->color, 255, 255);
    snprintf(l->name, sizeof l->name, "%s", name);
    t->layer_section[t->layer_count++] = section;
}

/* "[picture sky]": its kind and name. `make` on the first time through the file, when things get their places. */
static SectionKind open_section(Reader *r, char *line, int section, bool make, int *which)
{
    VisTheme *t = r->t;
    size_t n = strlen(line);
    if (line[n - 1] != ']') {
        fail(r, "a ] is missing");
        return SEC_NONE;
    }
    line[n - 1] = '\0';
    char *word = trim(line + 1), *name = strpbrk(word, " \t");
    if (name) {
        *name++ = '\0';
        name = trim(name);
    }
    for (size_t i = 0; i < sizeof k_sections / sizeof k_sections[0]; i++) {
        if (strcmp(word, k_sections[i].word) != 0)
            continue;
        SectionKind kind = k_sections[i].kind;
        if (!make || r->failed)
            return kind;
        char tidy_name[NAME_LEN] = "";
        if (name && !plain_name(name, tidy_name))
            fail(r, "\"%.16s\" can't be a name (letters, digits and _, at most %d)", name, NAME_LEN - 1);
        if (kind == SEC_LAYER) {
            if (t->layer_count >= VT_LAYERS)
                fail(r, "a theme can have at most %d layers", VT_LAYERS);
            else
                new_layer(t, k_sections[i].layer, tidy_name, section);
            *which = t->layer_count - 1;
        } else if (kind == SEC_PARTICLES) {
            if (!name)
                fail(r, "particles need a name: [particles sparks]");
            else if (t->set_count >= VT_SETS)
                fail(r, "a theme can have at most %d kinds of particles", VT_SETS);
            else if (find_set(t, tidy_name) >= 0)
                fail(r, "the name %s is taken", tidy_name);
            else {
                Set *s = &t->sets[t->set_count++];
                snprintf(s->name, sizeof s->name, "%s", tidy_name);
                s->section = section;
                s->max = 32;
                s->from = s->spawn = s->life = s->pop = s->clear = -1;
            }
            *which = t->set_count - 1;
        }
        return kind;
    }
    fail(r, "[%.16s] isn't known", word);
    return SEC_NONE;
}

static void add_let(Reader *r, const char *name, int section, const char *value, int *first, int *count)
{
    VisTheme *t = r->t;
    if (t->let_count >= MAX_LETS) {
        fail(r, "the theme has too many lets");
        return;
    }
    int code = whole_formula(r, value);  /* before its name is known: it can't use itself */
    int slot = add_name(r, name, section);
    if (r->failed)
        return;
    if (*count == 0)
        *first = t->let_count;
    t->lets[t->let_count++] = (Let){ slot, code };
    (*count)++;
}

static void theme_line(Reader *r, const char *key, char *value, bool first_time)
{
    VisTheme *t = r->t;
    if (!first_time)
        return;
    if (strcmp(key, "name") == 0) {
        snprintf(t->name, sizeof t->name, "%s", value);
        /* Not cut in the middle of a letter. */
        size_t n = strlen(t->name);
        if (n + 1 == sizeof t->name) {
            while (n > 0 && ((unsigned char)t->name[n - 1] & 0xC0) == 0x80)
                n--;
            if (n > 0 && ((unsigned char)t->name[n - 1] & 0x80))
                n--;
            t->name[n] = '\0';
        }
    } else if (strcmp(key, "preview") == 0) {
        if (!safe_file(value))
            fail(r, "\"%.20s\" must be a file in the theme's folder", value);
        else
            snprintf(t->preview, sizeof t->preview, "%s", value);
    } else if (strcmp(key, "background") == 0) {
        static const char *const k_grounds[3] = { "auto", "dark", "light" };
        t->light = choice(r, value, k_grounds, 3) - 1;
    } else if (strcmp(key, "format") == 0) {
        r->format = strcmp(value, "1") == 0 ? 1 : (strcmp(value, "2") == 0 ? 2 : 0);
        if (!r->format)
            fail(r, "this theme needs a newer Aqua Wave");
    } else if (strcmp(key, "author") != 0 && strcmp(key, "about") != 0) {
        fail(r, "%.20s isn't known in [theme]", key);
    }
}

static void picture_line(Reader *r, const char *key, char *value)
{
    VisTheme *t = r->t;
    char name[NAME_LEN];
    bool sharp = false;
    char *comma = strchr(value, ',');
    if (comma) {
        *comma++ = '\0';
        if (strcmp(trim(comma), "sharp") != 0)
            fail(r, "only \"sharp\" can follow a picture's file");
        sharp = true;
        value = trim(value);
    }
    if (!plain_name(key, name))
        fail(r, "\"%.16s\" can't be a name", key);
    else if (!safe_file(value))
        fail(r, "\"%.20s\" must be a file in the theme's folder", value);
    else if (t->picture_count >= VT_PICTURES)
        fail(r, "a theme can have at most %d pictures", VT_PICTURES);
    for (int i = 0; i < t->picture_count; i++)
        if (!r->failed && strcmp(t->pictures[i].name, name) == 0)
            fail(r, "the name %s is taken", name);
    if (r->failed)
        return;
    VtPicture *p = &t->pictures[t->picture_count++];
    snprintf(p->name, sizeof p->name, "%s", name);
    snprintf(p->file, sizeof p->file, "%.63s", value);
    p->sharp = sharp;
}

static void function_line(Reader *r, char *key, const char *value)
{
    VisTheme *t = r->t;
    char *open = strchr(key, '('), *close = open ? strchr(open, ')') : NULL;
    if (!close || close[1]) {
        fail(r, "write a function as name(a, b) = formula");
        return;
    }
    if (t->fn_count >= MAX_FNS) {
        fail(r, "the theme has too many functions");
        return;
    }
    *open = *close = '\0';
    Function *fn = &t->fns[t->fn_count];
    memset(fn, 0, sizeof *fn);
    if (!plain_name(trim(key), fn->name) || known_everywhere(t, fn->name)) {
        fail(r, "\"%.16s\" can't be a function's name", key);
        return;
    }
    char *list = trim(open + 1);
    while (list && *list && !r->failed) {
        char *next = strchr(list, ',');
        if (next)
            *next++ = '\0';
        if (fn->param_count >= MAX_PARAMS || !plain_name(trim(list), fn->params[fn->param_count]))
            fail(r, "a function can use up to %d names", MAX_PARAMS);
        else
            fn->param_count++;
        list = next ? trim(next) : NULL;
    }
    if (r->failed)
        return;
    r->fn = fn;
    fn->code = whole_formula(r, value);
    r->fn = NULL;
    fn->depth = r->max_depth + 1;
    t->fn_count++;
}

static void table_line(Reader *r, const char *key, char *value)
{
    VisTheme *t = r->t;
    char name[NAME_LEN];
    if (!plain_name(key, name) || known_everywhere(t, name)) {
        fail(r, "\"%.16s\" can't be a table's name", key);
        return;
    }
    if (t->table_count >= MAX_TABLES) {
        fail(r, "the theme has too many tables");
        return;
    }
    Table *tb = &t->tables[t->table_count];
    snprintf(tb->name, sizeof tb->name, "%s", name);
    tb->first = t->number_count;
    tb->count = 0;
    r->p = value;
    do {
        int at = t->code_count;
        read_formula(r);
        if (r->failed)
            return;
        if (t->code[at].op != OP_NUM || t->code[at + 1].op != OP_END) {
            fail(r, "a table can only have numbers");
            return;
        }
        if (t->number_count >= MAX_TABLE_NUMBERS) {
            fail(r, "the theme's tables are too long");
            return;
        }
        t->numbers[t->number_count++] = t->code[at].num;
        tb->count++;
        t->code_count = at;
    } while (take(r, ","));
    skip_space(r);
    if (*r->p)
        fail(r, "\"%.12s\" wasn't expected", r->p);
    t->table_count++;
}

/* "let name" or "keep name": the name, or NULL. */
static const char *named(char *key, const char *word, char name[NAME_LEN])
{
    size_t n = strlen(word);
    if (strncmp(key, word, n) != 0 || (key[n] != ' ' && key[n] != '\t'))
        return NULL;
    return plain_name(trim(key + n), name) ? name : NULL;
}

static void particle_line(Reader *r, Set *s, char *key, char *value)
{
    VisTheme *t = r->t;
    char name[NAME_LEN];
    if (named(key, "keep", name)) {
        if (s->keep_count >= VT_KEEP_MAX) {
            fail(r, "a particle can keep at most %d numbers", VT_KEEP_MAX);
            return;
        }
        int code = whole_formula(r, value);
        int slot = add_name(r, name, s->section);
        s->keep_code[s->keep_count] = code;
        s->keep_slot[s->keep_count++] = slot;
    } else if (named(key, "let", name)) {
        add_let(r, name, s->section, value, &s->let_first, &s->let_count);
    } else if (strcmp(key, "max") == 0) {
        s->max = atoi(value);
        if (s->max < 1 || s->max > VT_SET_MAX)
            fail(r, "max should be from 1 to %d", VT_SET_MAX);
    } else if (strcmp(key, "from") == 0) {
        s->from = find_set(t, value);
        if (s->from < 0 || s->from >= (int)(s - t->sets))
            fail(r, "from needs particles that come earlier");
        else
            r->from_scope = t->sets[s->from].section;
    } else if (strcmp(key, "spawn") == 0) {
        s->spawn = whole_formula(r, value);
    } else if (strcmp(key, "life") == 0) {
        s->life = whole_formula(r, value);
    } else if (strcmp(key, "pop") == 0) {
        s->pop = whole_formula(r, value);
    } else if (strcmp(key, "clear") == 0) {
        s->clear = whole_formula(r, value);
    } else {
        fail(r, "%.20s isn't known in [particles]", key);
    }
}

static void layer_line(Reader *r, VtLayer *l, char *key, char *value)
{
    VisTheme *t = r->t;
    char name[NAME_LEN];
    if (named(key, "let", name)) {
        add_let(r, name, r->section, value, &l->let_first, &l->let_count);
        return;
    }
    for (size_t i = 0; i < sizeof k_props / sizeof k_props[0]; i++)
        if (strcmp(key, k_props[i].word) == 0) {
            if (k_props[i].prop == VP_DEPTH && r->format < 2) {
                fail(r, "depth needs format = 2 in [theme]"); /* versions before 1.2.0 don't know it */
                return;
            }
            l->code[k_props[i].prop] = whole_formula(r, value);
            l->has |= 1u << k_props[i].prop;
            return;
        }
    if (strcmp(key, "part") == 0) {
        r->p = value;
        for (int i = 0; i < 4 && !r->failed; i++) {
            l->code[VP_PART_X + i] = read_formula(r);
            if (i < 3 && !take(r, ","))
                fail(r, "part needs four numbers: x, y, width, height");
        }
        l->has |= 1u << VP_PART_X;
        skip_space(r);
        if (!r->failed && *r->p)
            fail(r, "\"%.12s\" wasn't expected", r->p);
    } else if (strcmp(key, "count") == 0) {
        l->count = whole_formula(r, value);
    } else if (strcmp(key, "show") == 0) {
        l->show = whole_formula(r, value);
    } else if (strcmp(key, "each") == 0) {
        l->each = (int8_t)find_set(t, value);
        if (l->each < 0)
            fail(r, "there are no particles called %.16s", value);
        else
            r->set_scope = t->sets[l->each].section;
    } else if (strcmp(key, "color") == 0) {
        read_colors(r, value, &l->color);
    } else if (strcmp(key, "color2") == 0 || strcmp(key, "artist_color") == 0) {
        read_colors(r, value, &l->color2);
    } else if (strcmp(key, "lyric_color") == 0) {
        read_colors(r, value, &l->color3);
    } else if (strcmp(key, "picture") == 0) {
        l->picture = 127;
        for (int i = 0; i < t->picture_count; i++)
            if (strcmp(value, t->pictures[i].name) == 0)
                l->picture = (int8_t)i;
        for (int i = 0; i < VT_BUILTIN_COUNT && l->picture == 127; i++)
            if (strcmp(value, k_builtins[i]) == 0)
                l->picture = (int8_t)(-1 - i);
        if (l->picture == 127) {
            l->picture = -1;
            fail(r, "there is no picture called %.16s in [pictures]", value);
        }
    } else if (strcmp(key, "text") == 0) {
        static const char *const k_says[VT_SAY_WORDS] = { "title", "artist", "album", "lyric", "next-title",
                                                          "next-artist", "time", "length" };
        size_t n = strlen(value);
        if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
            value[n - 1] = '\0';
            if (n - 2 >= sizeof l->words)
                fail(r, "this text is too long");
            snprintf(l->words, sizeof l->words, "%.95s", value + 1);
            l->say = VT_SAY_WORDS;
        } else {
            l->say = (uint8_t)choice(r, value, k_says, VT_SAY_WORDS);
        }
    } else if (strcmp(key, "align") == 0) {
        static const char *const k_aligns[3] = { "left", "center", "right" };
        l->align = (uint8_t)choice(r, value, k_aligns, 3);
    } else if (strcmp(key, "font") == 0) {
        static const char *const k_fonts[6] = { "system", "cute", "mono", "marker", "sans", "pixel" };
        l->font = (uint8_t)choice(r, value, k_fonts, 6);
    } else if (strcmp(key, "style") == 0) {
        static const char *const k_styles[2] = { "plain", "pixel" };
        l->sharp = choice(r, value, k_styles, 2) == 1;
    } else if (strcmp(key, "shadow") == 0) {
        l->shadow = read_onoff(r, value);
    } else if (strcmp(key, "typed") == 0) {
        l->typed = read_onoff(r, value);
    } else if (strcmp(key, "lyric") == 0) {
        l->lyric = read_onoff(r, value);
    } else {
        fail(r, "%.20s isn't known here", key);
    }
}

/* Splits "key = value" ("key += value" sets `adds`). */
static char *split_line(char *line, bool *adds)
{
    /* The first = that isn't part of a comparison: keys have none, so the first one it is. */
    char *eq = strchr(line, '=');
    if (!eq)
        return NULL;
    *adds = eq > line && eq[-1] == '+';
    if (*adds)
        eq[-1] = '\0';
    *eq = '\0';
    return trim(eq + 1);
}

/* Goes through the file: first to give everything its place, so formulas can use what comes later, then to read it. */
static void read_file(Reader *r, const char *text, bool first_time)
{
    VisTheme *t = r->t;
    static const char k_mark[] = "\xEF\xBB\xBF"; /* Windows' Notepad puts this first */
    if (strncmp(text, k_mark, 3) == 0)
        text += 3;
    char line[LINE_MAX_];
    int number = 0, section = -1, which = 0, layer = -1, set = -1, value_at = 0;
    SectionKind kind = SEC_NONE;
    bool too_long;
    while (!r->failed && next_line(&text, &number, &r->line, line, sizeof line, &too_long)) {
        if (too_long)
            fail(r, "this line is too long");
        if (!line[0] || r->failed)
            continue;
        if (line[0] == '[') {
            section++;
            kind = open_section(r, line, section, first_time, &which);
            layer += kind == SEC_LAYER;
            set += kind == SEC_PARTICLES;
            r->section = kind == SEC_LAYER || kind == SEC_PARTICLES ? section : -1;
            r->set_scope = r->from_scope = -1;
            continue;
        }
        bool adds = false;
        char *value = split_line(line, &adds), *key = trim(line);
        if (!value || !key[0]) {
            fail(r, "write it as name = value");
            continue;
        }
        if (kind == SEC_THEME) {
            theme_line(r, key, value, first_time);
        } else if (kind == SEC_VALUES) {
            char name[NAME_LEN];
            if (first_time) {
                if (!plain_name(key, name))
                    fail(r, "\"%.16s\" can't be a name", key);
                else if (t->value_count >= MAX_VALUES)
                    fail(r, "the theme has too many values");
                else {
                    int slot = add_name(r, name, -1);
                    t->values[t->value_count++] = (Value){ slot, -1, adds };
                }
            } else {
                t->values[value_at++].code = whole_formula(r, value);
            }
            continue;
        } else if (kind == SEC_PICTURES) {
            if (first_time)
                picture_line(r, key, value);
        } else if (kind == SEC_NONE) {
            fail(r, "start with [theme]");
        } else if (!first_time) {
            if (kind == SEC_FUNCTIONS)
                function_line(r, key, value);
            else if (kind == SEC_TABLES)
                table_line(r, key, value);
            else if (kind == SEC_PARTICLES)
                particle_line(r, &t->sets[set], key, value);
            else
                layer_line(r, &t->layers[layer], key, value);
        }
        if (adds)
            fail(r, "+= only works in [values]");
    }
}

VisTheme *vistheme_parse(const char *text, char *error, size_t error_size)
{
    if (error && error_size)
        error[0] = '\0';
    VisTheme *t = calloc(1, sizeof *t);
    Reader r = { .t = t, .error = error, .error_size = error_size, .format = 1, .section = -1, .set_scope = -1, .from_scope = -1 };
    if (!t) {
        fail(&r, "there isn't enough memory");
        return NULL;
    }
    t->light = -1;
    for (int i = 0; i < S_BUILTIN; i++)
        add_name(&r, k_words[i], -1);
    read_file(&r, text, true);
    if (!r.failed)
        read_file(&r, text, false);
    if (!r.failed) {
        r.line = 0;
        if (!t->name[0])
            fail(&r, "The theme has no name: add name = ... under [theme]");
        else if (t->layer_count == 0)
            fail(&r, "The theme has no layers to draw");
    }
    if (r.failed) {
        free(t);
        return NULL;
    }
    /* An artist or lyric without a colour of its own takes the title's. */
    for (int i = 0; i < t->layer_count; i++) {
        VtLayer *l = &t->layers[i];
        if (!l->color2.count[0])
            l->color2 = l->color;
        if (!l->color3.count[0])
            l->color3 = l->color;
    }
    vistheme_start(t, 1);
    return t;
}

void vistheme_free(VisTheme *t)
{
    free(t);
}

/* ---- From a folder ------------------------------------------------------------------------------------------ */

int vistheme_texture_size(int w, int h)
{
    int side = w > h ? w : h;
    if (w < 1 || h < 1 || side > VT_PICTURE_MAX)
        return 0;
    int size = 8;
    while (size < side)
        size *= 2;
    return size;
}

bool vistheme_png_size(const uint8_t *head, size_t size, int *w, int *h)
{
    static const uint8_t k_png[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (size < 24 || memcmp(head, k_png, 8) != 0 || memcmp(head + 12, "IHDR", 4) != 0)
        return false;
    uint32_t v[2];
    for (int i = 0; i < 2; i++) {
        const uint8_t *p = head + 16 + i * 4;
        v[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        if (v[i] == 0 || v[i] > 65535u)
            return false;
    }
    *w = (int)v[0];
    *h = (int)v[1];
    return true;
}

static char *read_text(const char *folder, size_t max, bool whole)
{
    char path[512];
    if (snprintf(path, sizeof path, "%s/" VT_FILE, folder) >= (int)sizeof path)
        return NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    char *text = malloc(max + 1);
    size_t n = text ? fread(text, 1, max, f) : 0;
    bool more = n == max && fgetc(f) != EOF;
    fclose(f);
    if (!text || (whole && more)) {
        free(text);
        return NULL;
    }
    text[n] = '\0';
    return text;
}

VisTheme *vistheme_load(const char *folder, char *error, size_t error_size)
{
    char *text = read_text(folder, VT_FILE_MAX, true);
    if (!text) {
        snprintf(error, error_size, "Its " VT_FILE " couldn't be read");
        return NULL;
    }
    VisTheme *t = vistheme_parse(text, error, error_size);
    free(text);
    int pixels = 0;
    for (int i = 0; t && i < t->picture_count; i++) {
        VtPicture *p = &t->pictures[i];
        char path[640];
        uint8_t head[24];
        snprintf(path, sizeof path, "%s/%s", folder, p->file);
        FILE *f = fopen(path, "rb");
        size_t n = f ? fread(head, 1, sizeof head, f) : 0;
        if (f)
            fclose(f);
        const char *wrong = NULL;
        if (!f)
            wrong = "is missing";
        else if (!vistheme_png_size(head, n, &p->w, &p->h))
            wrong = "isn't a PNG picture";
        else {
            int size = vistheme_texture_size(p->w, p->h);
            pixels += size * size;
            if (!size)
                wrong = "is too big (512 pixels a side at most)";
            else if (pixels > VT_PIXELS_MAX)
                wrong = "is one too many: the pictures take too much memory";
        }
        if (wrong) {
            snprintf(error, error_size, "%s %s", p->file, wrong);
            free(t);
            t = NULL;
        }
    }
    return t;
}

bool vistheme_peek(const char *folder, char *name, size_t name_size, char *preview, size_t preview_size)
{
    char *text = read_text(folder, 2048, false);
    if (!text)
        return false;
    name[0] = preview[0] = '\0';
    const char *p = strncmp(text, "\xEF\xBB\xBF", 3) == 0 ? text + 3 : text;
    char line[LINE_MAX_];
    int number = 0, started = 0;
    bool too_long, adds, inside = false;
    while (next_line(&p, &number, &started, line, sizeof line, &too_long)) {
        if (line[0] == '[') {
            if (inside)
                break;
            inside = strncmp(line, "[theme]", 7) == 0;
            continue;
        }
        char *value = split_line(line, &adds), *key = trim(line);
        if (!inside || !value)
            continue;
        if (strcmp(key, "name") == 0)
            snprintf(name, name_size, "%s", value);
        else if (strcmp(key, "preview") == 0 && safe_file(value))
            snprintf(preview, preview_size, "%s", value);
    }
    free(text);
    return true;
}

/* ---- Using it ------------------------------------------------------------------------------------------------- */

const char *vistheme_name(const VisTheme *t)
{
    return t->name;
}

int vistheme_picture_count(const VisTheme *t)
{
    return t->picture_count;
}

const VtPicture *vistheme_picture(const VisTheme *t, int i)
{
    return &t->pictures[i];
}

int vistheme_light(const VisTheme *t)
{
    return t->light;
}

int vistheme_layer_count(const VisTheme *t)
{
    return t->layer_count;
}

bool vistheme_too_heavy(const VisTheme *t)
{
    return t->heavy;
}

void vistheme_start(VisTheme *t, uint32_t seed)
{
    memset(t->slots, 0, sizeof t->slots);
    memset(t->particles, 0, sizeof t->particles);
    for (int i = 0; i < t->set_count; i++) {
        t->sets[i].alive = 0;
        t->sets[i].born = 0;
    }
    for (int i = 0; i < t->layer_count; i++)
        t->layers[i].height = t->layers[i].slide = 0.0f;
    t->seed = seed;
    t->heavy = false;
}

static void show_music(VisTheme *t, const VtMusic *m)
{
    float *s = t->slots;
    t->music = m;
    s[S_T] = m->t;
    s[S_LEVEL] = m->level;
    s[S_BASS] = m->bass;
    s[S_BEAT] = m->beat;
    s[S_ONBEAT] = m->on_beat;
    s[S_PLAYING] = m->playing;
    s[S_ANIM] = m->anim;
    s[S_DARK] = m->dark;
    s[S_COVER] = m->cover;
    s[S_LYRICS] = m->lyrics;
    s[S_LINE] = m->line;
    s[S_LINETIME] = m->line_time;
    s[S_NEWSONG] = m->new_song;
    s[S_SECONDS] = m->seconds;
    s[S_LENGTH] = m->length;
    s[S_PROGRESS] = m->length > 0.0f ? tidy(m->seconds / m->length) : 0.0f;
    s[S_UPCOMING] = (float)m->upcoming;
    s[S_PI] = 3.14159265f;
}

static void run_lets(VisTheme *t, int first, int count)
{
    for (int i = 0; i < count; i++)
        t->slots[t->lets[first + i].slot] = eval(t, t->lets[first + i].code, 0.0f);
}

/* Puts a particle's numbers where formulas find them. */
static void show_particle(VisTheme *t, const Particle *p)
{
    const Set *s = &t->sets[p->set];
    t->slots[S_AGE] = p->age;
    t->slots[S_LIFE] = p->life;
    t->slots[S_U] = p->life > 0.0f ? (p->age < p->life ? p->age / p->life : 1.0f) : 0.0f;
    t->slots[S_K] = p->k;
    for (int i = 0; i < 4; i++)
        t->slots[S_R1 + i] = p->r[i];
    for (int i = 0; i < s->keep_count; i++)
        t->slots[s->keep_slot[i]] = p->keep[i];
    run_lets(t, s->let_first, s->let_count);
}

static void give_birth(VisTheme *t, int set, int count)
{
    Set *s = &t->sets[set];
    for (int i = 0; i < VT_PARTICLES && count > 0 && s->alive < s->max; i++) {
        Particle *p = &t->particles[i];
        if (p->alive)
            continue;
        count--;
        memset(p, 0, sizeof *p);
        p->set = (uint8_t)set;
        p->k = (float)(s->born++ % 100000u);
        t->slots[S_K] = p->k;
        t->slots[S_AGE] = t->slots[S_U] = 0.0f;
        for (int j = 0; j < 4; j++)
            t->slots[S_R1 + j] = p->r[j] = random01(t);
        for (int j = 0; j < s->keep_count; j++)
            t->slots[s->keep_slot[j]] = p->keep[j] = eval(t, s->keep_code[j], 0.0f);
        p->life = t->slots[S_LIFE] = eval(t, s->life, 60.0f);
        if (p->life > 0.0f) {
            p->alive = true;
            s->alive++;
        }
    }
}

static void step_particles(VisTheme *t)
{
    for (int k = 0; k < t->set_count; k++) {
        Set *s = &t->sets[k];
        bool clear = eval(t, s->clear, 0.0f) != 0.0f;
        for (int i = 0; i < VT_PARTICLES && s->alive > 0; i++) {
            Particle *p = &t->particles[i];
            if (!p->alive || p->set != k)
                continue;
            p->age += 1.0f;
            bool gone = clear || p->age >= p->life;
            if (!gone && s->pop >= 0) {
                show_particle(t, p);
                if (eval(t, s->pop, 0.0f) != 0.0f) {
                    gone = true;
                    p->alive = false;
                    s->alive--;
                    /* What it breaks into can use its numbers. */
                    for (int c = k + 1; c < t->set_count; c++)
                        if (t->sets[c].from == k) {
                            int n = to_int(eval(t, t->sets[c].spawn, 6.0f));
                            float r[4];
                            memcpy(r, &t->slots[S_R1], sizeof r);
                            give_birth(t, c, n);
                            memcpy(&t->slots[S_R1], r, sizeof r);
                        }
                    continue;
                }
            }
            if (gone) {
                p->alive = false;
                s->alive--;
            }
        }
        if (s->from < 0)
            give_birth(t, k, to_int(eval(t, s->spawn, 0.0f)));
    }
}

void vistheme_step(VisTheme *t, const VtMusic *m)
{
    show_music(t, m);
    t->fuel = VT_FUEL;
    t->drawn = false;
    for (int i = 0; i < t->value_count; i++) {
        const Value *v = &t->values[i];
        if (v->adds && !m->anim)
            continue;
        float n = eval(t, v->code, 0.0f);
        t->slots[v->slot] = v->adds ? tidy(t->slots[v->slot] + n) : n;
    }
    if (m->anim)
        step_particles(t);
    t->music = NULL;
}

void vistheme_frame(VisTheme *t, const VtMusic *m)
{
    show_music(t, m);
    t->fuel = VT_FUEL;
    /* Drawn again before the next step, for the other eye: with the same random numbers. */
    if (t->drawn)
        t->seed = t->drawn_seed;
    t->drawn_seed = t->seed;
    t->drawn = true;
}

static int next_particle(const VisTheme *t, int set, int from)
{
    for (int i = from; i < VT_PARTICLES; i++)
        if (t->particles[i].alive && t->particles[i].set == set)
            return i;
    return -1;
}

void vistheme_begin(VisTheme *t, int layer)
{
    const VtLayer *l = &t->layers[layer];
    t->at_layer = layer;
    t->at_copy = 0;
    t->loaded = false;
    t->at_particle = l->each >= 0 ? next_particle(t, l->each, 0) : 0;
    t->copies = 1;
}

VtLayer *vistheme_next(VisTheme *t, float *out)
{
    VtLayer *l = &t->layers[t->at_layer];
    static const float k_defaults[VP_COUNT] = {
        [VP_W] = 0.0f, [VP_RADIUS] = 0.0f, [VP_ALPHA] = 1.0f, [VP_SIZE] = 16.0f, [VP_LINES] = 1.0f, [VP_GAP] = 6.0f,
        [VP_LYRIC_LINES] = 2.0f,
    };
    while (t->at_particle >= 0 && t->fuel > 0) {
        if (!t->loaded) {
            t->slots[S_I] = 0.0f;
            if (l->each >= 0)
                show_particle(t, &t->particles[t->at_particle]);
            t->copies = to_int(eval(t, l->count, 1.0f));
            if (t->copies > VT_COPIES_MAX)
                t->copies = VT_COPIES_MAX;
            t->slots[S_N] = (float)t->copies;
            t->at_copy = 0;
            t->loaded = true;
        }
        if (t->at_copy >= t->copies) {
            t->at_particle = l->each >= 0 ? next_particle(t, l->each, t->at_particle + 1) : -1;
            t->loaded = false;
            continue;
        }
        t->slots[S_I] = (float)t->at_copy++;
        run_lets(t, l->let_first, l->let_count);
        if (eval(t, l->show, 1.0f) == 0.0f)
            continue;
        for (int i = 0; i < VP_COUNT; i++)
            out[i] = eval(t, l->code[i], i == VP_PICK ? t->slots[S_I] : k_defaults[i]);
        return t->fuel > 0 ? l : NULL;
    }
    return NULL;
}

const VtColor *vistheme_color(const VtColors *c, bool dark, float pick)
{
    int count = c->count[dark ? 1 : 0], k = count > 0 ? to_int(floorf(pick)) % count : 0;
    return &c->c[dark ? 1 : 0][k < 0 ? k + count : k];
}

bool vistheme_eval(VisTheme *t, const char *formula, float *value, char *error, size_t error_size)
{
    Reader r = { .t = t, .error = error, .error_size = error_size, .format = 1, .section = -1, .set_scope = -1, .from_scope = -1 };
    int before = t->code_count;
    int code = whole_formula(&r, formula);
    t->fuel = VT_FUEL;
    *value = r.failed ? 0.0f : eval(t, code, 0.0f);
    t->code_count = before;
    return !r.failed;
}
