#define JSMN_STRICT
#include "jsmn.h" /* implementation */

#include "jcl_json.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* Writer                                                              */

static inline void flag(jw_t *w, uint8_t f, bool on) {
    if (on) w->flags |= f;
    else w->flags &= (uint8_t)~f;
}

/* Appends n bytes (terminated) and returns where they go, or NULL (and the
 * error flag) if they don't fit. */
static char *grow(jw_t *w, size_t n) {
    if (jw_failed(w)) {
        return NULL;
    }
    if (n > (size_t)(w->cap - w->len - 1)) {
        w->flags |= JW_F_ERR;
        return NULL;
    }
    char *p = w->buf + w->len;
    w->len += n;
    p[n] = '\0';
    return p;
}

static void put(jw_t *w, const char *s, size_t n) {
    char *p = grow(w, n);
    if (p) {
        memcpy(p, s, n);
    }
}

static void putc_(jw_t *w, char c) { put(w, &c, 1); }

static void pre_value(jw_t *w) {
    if (w->flags & JW_F_KEY) {
        flag(w, JW_F_KEY, false);
    } else if (w->flags & JW_F_COMMA) {
        putc_(w, ',');
    }
}

void jw_init(jw_t *w, char *buf, size_t cap) {
    memset(w, 0, sizeof(*w));
    w->buf = buf;
    w->cap = (uint16_t)(cap > 0xffff ? 0xffff : cap);
    if (cap) {
        buf[0] = '\0';
    } else {
        w->flags = JW_F_ERR;
    }
}

void jw_obj(jw_t *w) {
    pre_value(w);
    putc_(w, '{');
    flag(w, JW_F_COMMA, false);
}
void jw_obj_end(jw_t *w) {
    putc_(w, '}');
    flag(w, JW_F_COMMA, true);
}
void jw_arr(jw_t *w) {
    pre_value(w);
    putc_(w, '[');
    flag(w, JW_F_COMMA, false);
}
void jw_arr_end(jw_t *w) {
    putc_(w, ']');
    flag(w, JW_F_COMMA, true);
}

static const char k_hex[] = "0123456789abcdef";

/* Quoted string; runs of plain characters go out in one piece. */
static void       raw_str(jw_t *w, const char *s) {
    putc_(w, '"');
    for (const char *run = s;; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 0x20 && c != '"' && c != '\\') {
            continue;
        }
        put(w, run, (size_t)(s - run));
        if (!c) {
            break;
        }
        char e[6] = {'\\', 'u', '0', '0', k_hex[c >> 4], k_hex[c & 0xf]};
        if (c == '"' || c == '\\') {
            e[1] = (char)c;
            put(w, e, 2);
        } else {
            put(w, e, 6);
        }
        run = s + 1;
    }
    putc_(w, '"');
}

/* "k": (the value follows) */
static void key_(jw_t *w, const char *k) {
    pre_value(w);
    raw_str(w, k);
    putc_(w, ':');
}

void jw_key(jw_t *w, const char *k) {
    key_(w, k);
    flag(w, JW_F_KEY, true);
}

void jw_str(jw_t *w, const char *s) {
    pre_value(w);
    raw_str(w, s);
    flag(w, JW_F_COMMA, true);
}

/* Decimal digits of v ending at end; returns where they start. 64-bit
 * division is a libgcc call: one per 9 digits, the rest is 32-bit. */
static char *fmt_uint(char *end, uint64_t v) {
    while (v > UINT32_MAX) {
        uint64_t q = v / 1000000000u;
        uint32_t r = (uint32_t)(v - q * 1000000000u);
        for (int i = 0; i < 9; i++) {
            *--end = (char)('0' + r % 10);
            r /= 10;
        }
        v = q;
    }
    uint32_t u = (uint32_t)v;
    do {
        *--end = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    return end;
}

static void int_(jw_t *w, int64_t v) {
    char  tmp[21];
    char *end = tmp + sizeof(tmp);
    char *p   = fmt_uint(end, v < 0 ? 0 - (uint64_t)v : (uint64_t)v);
    if (v < 0) {
        *--p = '-';
    }
    put(w, p, (size_t)(end - p));
}

void jw_int(jw_t *w, int64_t v) {
    pre_value(w);
    int_(w, v);
    flag(w, JW_F_COMMA, true);
}

void jw_bool(jw_t *w, bool v) {
    pre_value(w);
    put(w, v ? "true" : "false", v ? 4 : 5);
    flag(w, JW_F_COMMA, true);
}

static void fixed_(jw_t *w, int32_t v, int decimals) {
    uint32_t a     = v < 0 ? (uint32_t)(-(int64_t)v) : (uint32_t)v;
    uint32_t scale = 1;
    for (int i = 0; i < decimals; i++) {
        scale *= 10;
    }
    char  tmp[24]; /* "-4294967295.999999999" at most */
    char *end = tmp + sizeof(tmp), *p = end;
    if (decimals > 0) {
        uint32_t frac = a % scale;
        for (uint32_t s = scale / 10; s; s /= 10) {
            *--p = (char)('0' + frac % 10);
            frac /= 10;
        }
        *--p = '.';
    }
    p = fmt_uint(p, a / scale);
    if (v < 0) {
        *--p = '-';
    }
    put(w, p, (size_t)(end - p));
}

void jw_fixed(jw_t *w, int32_t v, int decimals) {
    pre_value(w);
    fixed_(w, v, decimals);
    flag(w, JW_F_COMMA, true);
}

/* Key and value in one call (the most common use). */

void jw_kstr(jw_t *w, const char *k, const char *v) {
    key_(w, k);
    raw_str(w, v);
    flag(w, JW_F_COMMA, true);
}

void jw_kint(jw_t *w, const char *k, int64_t v) {
    key_(w, k);
    int_(w, v);
    flag(w, JW_F_COMMA, true);
}

void jw_kbool(jw_t *w, const char *k, bool v) {
    key_(w, k);
    put(w, v ? "true" : "false", v ? 4 : 5);
    flag(w, JW_F_COMMA, true);
}

void jw_kfixed(jw_t *w, const char *k, int32_t v, int dec) {
    key_(w, k);
    fixed_(w, v, dec);
    flag(w, JW_F_COMMA, true);
}

void jw_hex(jw_t *w, const uint8_t *p, size_t n) {
    pre_value(w);
    char *o = grow(w, 2 * n + 2);
    if (o) {
        *o++ = '"';
        for (size_t i = 0; i < n; i++) {
            *o++ = k_hex[p[i] >> 4];
            *o++ = k_hex[p[i] & 0xf];
        }
        *o = '"';
    }
    flag(w, JW_F_COMMA, true);
}

/* ------------------------------------------------------------------ */
/* Reader                                                              */

bool jr_parse(jr_t *r, const char *js, size_t len, jsmntok_t *toks, int max) {
    jsmn_parser p;
    jsmn_init(&p);
    int n = jsmn_parse(&p, js, len, toks, (unsigned)max);
    r->js = js;
    r->t  = toks;
    r->n  = n > 0 ? n : 0;
    return n > 0;
}

int jr_skip(const jr_t *r, int i) {
    int end = r->t[i].end;
    for (i++; i < r->n && r->t[i].start < end; i++) {}
    return i;
}

static bool tok_eq(const jr_t *r, int i, const char *s) {
    const jsmntok_t *t = &r->t[i];
    size_t           n = (size_t)(t->end - t->start);
    return t->type == JSMN_STRING && strlen(s) == n && memcmp(r->js + t->start, s, n) == 0;
}

int jr_find(const jr_t *r, int obj, const char *key) {
    if (obj < 0 || obj >= r->n || r->t[obj].type != JSMN_OBJECT) {
        return -1;
    }
    int i = obj + 1;
    for (int k = 0; k < r->t[obj].size && i + 1 < r->n; k++) {
        if (tok_eq(r, i, key)) {
            return i + 1;
        }
        i = jr_skip(r, i + 1);
    }
    return -1;
}

bool       jr_is_obj(const jr_t *r, int i) { return i >= 0 && i < r->n && r->t[i].type == JSMN_OBJECT; }
bool       jr_is_arr(const jr_t *r, int i) { return i >= 0 && i < r->n && r->t[i].type == JSMN_ARRAY; }

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool jr_str(const jr_t *r, int i, char *dst, size_t cap) {
    if (i < 0 || i >= r->n || r->t[i].type != JSMN_STRING || cap == 0) {
        return false;
    }
    const char *s = r->js + r->t[i].start;
    const char *e = r->js + r->t[i].end;
    size_t      n = 0;
    while (s < e) {
        char c = *s++;
        if (c == '\\') {
            if (s >= e) return false;
            char x = *s++;
            switch (x) {
            case '"':
            case '\\':
            case '/':  c = x; break;
            case 'b':  c = '\b'; break;
            case 'f':  c = '\f'; break;
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            case 'u':  {
                /* Only \u00XX (Latin-1 range as raw byte) is supported. */
                if (e - s < 4 || s[0] != '0' || s[1] != '0') return false;
                int hi = hexval(s[2]), lo = hexval(s[3]);
                if (hi < 0 || lo < 0) return false;
                c = (char)(hi << 4 | lo);
                s += 4;
                break;
            }
            default: return false;
            }
        }
        if (n + 1 >= cap) {
            return false;
        }
        dst[n++] = c;
    }
    dst[n] = '\0';
    return true;
}

bool jr_fixed(const jr_t *r, int i, int decimals, int32_t *out) {
    if (i < 0 || i >= r->n || r->t[i].type != JSMN_PRIMITIVE) {
        return false;
    }
    const char *s   = r->js + r->t[i].start;
    const char *e   = r->js + r->t[i].end;
    bool        neg = false;
    if (s < e && *s == '-') {
        neg = true;
        s++;
    }
    if (s >= e || *s < '0' || *s > '9') {
        return false;
    }
    int64_t v = 0;
    while (s < e && *s >= '0' && *s <= '9') {
        v = v * 10 + (*s++ - '0');
        if (v > INT32_MAX) return false;
    }
    int d = 0;
    if (s < e && *s == '.') {
        s++;
        if (s >= e || *s < '0' || *s > '9') return false;
        while (s < e && *s >= '0' && *s <= '9') {
            if (d < decimals) {
                v = v * 10 + (*s - '0');
                d++;
            }
            s++;
        }
    }
    if (s != e) {
        return false; /* exponent or junk */
    }
    for (; d < decimals; d++) {
        v *= 10;
    }
    if (v > INT32_MAX) {
        return false;
    }
    *out = neg ? -(int32_t)v : (int32_t)v;
    return true;
}

bool jr_int(const jr_t *r, int i, int32_t *out) {
    if (i < 0 || i >= r->n || r->t[i].type != JSMN_PRIMITIVE) {
        return false;
    }
    for (int k = r->t[i].start; k < r->t[i].end; k++) {
        if (r->js[k] == '.') return false;
    }
    return jr_fixed(r, i, 0, out);
}

bool jr_u64(const jr_t *r, int i, uint64_t *out) {
    if (i < 0 || i >= r->n || r->t[i].type != JSMN_PRIMITIVE) {
        return false;
    }
    uint64_t v = 0;
    int      n = 0;
    for (int k = r->t[i].start; k < r->t[i].end; k++, n++) {
        char c = r->js[k];
        if (c < '0' || c > '9' || n >= 19) return false;
        v = v * 10 + (uint64_t)(c - '0');
    }
    if (n == 0) return false;
    *out = v;
    return true;
}

bool jr_bool(const jr_t *r, int i, bool *out) {
    if (i < 0 || i >= r->n || r->t[i].type != JSMN_PRIMITIVE) {
        return false;
    }
    const char *s = r->js + r->t[i].start;
    int         n = r->t[i].end - r->t[i].start;
    if (n == 4 && memcmp(s, "true", 4) == 0) {
        *out = true;
        return true;
    }
    if (n == 5 && memcmp(s, "false", 5) == 0) {
        *out = false;
        return true;
    }
    return false;
}
