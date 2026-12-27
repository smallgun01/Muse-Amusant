/*
 * Amusant v2: learned IR signal store (amusant_store.h). Plain C, no
 * ESP-IDF dependency. Compiled with CONFIG_AMUSANT_IR_STORE.
 *
 * Locks: io serializes every port call (load, commit, wipe) and protects the
 * scratch buffers; ram protects state and the current image and is never
 * held across a port call. Order: io -> ram.
 */
#include "amusant_store.h"

#include <stdio.h>
#include <string.h>

#define FLAG_REMOTE 0x01u
#define PROTO_NEC 1u
#if CONFIG_AMUSANT_IR_LEARN_LONG
#define PROTO_LONG_LEARNED 2u
#endif
#define WIPE_MARK 1u

const char *amusant_store_state_name(amusant_store_state_t s)
{
    static const char *const names[AMUSANT_STORE_STATE_COUNT_] = {
        "unloaded", "ready", "damaged", "incompatible", "io_failed", "wiped", "failed_closed",
    };
    return ((int)s >= 0 && s < AMUSANT_STORE_STATE_COUNT_) ? names[s] : "invalid";
}

/* ------------------------------------------------------------ helpers */

uint32_t amusant_store_crc32(const uint8_t *buf, size_t len)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= buf[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16);
}

/* Length of s, looking at no more than max bytes (ISO C; strnlen is POSIX and not declared under -std=c11 on glibc). */
static size_t bounded_len(const char *s, size_t max)
{
    const char *z = (const char *)memchr(s, '\0', max);
    return z ? (size_t)(z - s) : max;
}
/* Bounded UTF-8, no control characters, not empty. */
bool amusant_store_label_valid(const char *label)
{
    if (!label) {
        return false;
    }
    size_t n = bounded_len(label, AMUSANT_STORE_LABEL_MAX + 1);
    if (n == 0 || n > AMUSANT_STORE_LABEL_MAX) {
        return false;
    }
    const uint8_t *s = (const uint8_t *)label;
    for (size_t i = 0; i < n;) {
        uint8_t c = s[i];
        size_t len;
        uint32_t cp;
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7F) {
                return false;
            }
            i++;
            continue;
        } else if ((c & 0xE0) == 0xC0) {
            len = 2;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            cp = c & 0x07;
        } else {
            return false;
        }
        if (i + len > n) {
            return false;
        }
        for (size_t k = 1; k < len; k++) {
            if ((s[i + k] & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        static const uint32_t min_cp[5] = {0, 0, 0x80, 0x800, 0x10000};
        if (cp < min_cp[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || (cp >= 0x80 && cp < 0xA0)) {
            return false;
        }
        i += len;
    }
    return true;
}

uint16_t amusant_store_parse_id(const char *record_id)
{
    if (!record_id || record_id[0] != 'i' || record_id[1] != 'r' || record_id[2] < '1' || record_id[2] > '9') {
        return 0;
    }
    uint32_t v = 0;
    for (const char *p = record_id + 2; *p; p++) {
        if (*p < '0' || *p > '9' || p - record_id > 6) {
            return 0;
        }
        v = v * 10u + (uint32_t)(*p - '0');
        if (v > AMUSANT_STORE_ID_MAX) {
            return 0;
        }
    }
    return (uint16_t)v;
}

void amusant_store_format_id(uint16_t id, char out[AMUSANT_RECORD_ID_MAX + 1])
{
    snprintf(out, AMUSANT_RECORD_ID_MAX + 1, "ir%u", (unsigned)id);
}

size_t amusant_store_nvs_entries(size_t bytes)
{
    /* blob index + up to two chunk headers (a chunk may be split at a page end) + data entries */
    return 3u + (bytes + AMUSANT_NVS_ENTRY_BYTES - 1u) / AMUSANT_NVS_ENTRY_BYTES;
}

bool amusant_store_budget_ok(size_t available_entries, size_t need_entries)
{
    if (need_entries > available_entries) {
        return false;
    }
    size_t after = available_entries - need_entries;
    size_t floor = available_entries / 2u;
    if (floor < AMUSANT_STORE_NVS_FLOOR_ENTRIES) {
        floor = AMUSANT_STORE_NVS_FLOOR_ENTRIES;
    }
    return after >= floor;
}

/* ------------------------------------------------------------ serialization */

void amusant_store_encode(const amusant_store_image_t *img, uint8_t out[AMUSANT_STORE_IMAGE_BYTES])
{
    memset(out, 0, AMUSANT_STORE_IMAGE_BYTES);
    put32(out, AMUSANT_STORE_MAGIC);
    out[4] = AMUSANT_STORE_SCHEMA;
    out[5] = AMUSANT_STORE_RECORD_BYTES;
    out[6] = AMUSANT_STORE_CAPACITY;
    out[7] = img->count;
    put32(out + 8, img->generation);
    put16(out + 12, img->next_id);
    for (unsigned i = 0; i < img->count && i < AMUSANT_STORE_CAPACITY; i++) {
        const amusant_store_record_t *r = &img->rec[i];
        uint8_t *p = out + AMUSANT_STORE_HEADER_BYTES + i * AMUSANT_STORE_RECORD_BYTES;
        put16(p, r->id);
        p[2] = r->remote_allowed ? FLAG_REMOTE : 0;
#if CONFIG_AMUSANT_IR_LEARN_LONG
        p[3] = r->kind ? r->kind : (r->frame.variant == AMUSANT_FRAME_LONG_LEARNED ? PROTO_LONG_LEARNED : PROTO_NEC);
#else
        p[3] = r->kind ? r->kind : PROTO_NEC;
#endif
        put16(p + 4, r->frame.address);
        p[6] = r->frame.command;
        p[7] = r->frame.variant;
        memcpy(p + 8, r->label, bounded_len(r->label, AMUSANT_STORE_LABEL_MAX));
    }
#if CONFIG_AMUSANT_IR_LEARN_LONG
    const size_t slots_off = AMUSANT_STORE_HEADER_BYTES + AMUSANT_STORE_CAPACITY * AMUSANT_STORE_RECORD_BYTES;
    for (unsigned s = 0; s < AMUSANT_STORE_LONG_SLOTS; s++) {
        const amusant_learnlong_frame_t *lf = &img->long_slot[s];
        uint8_t *sp = out + slots_off + s * AMUSANT_STORE_LONG_SLOT_BYTES;
        if (lf->proto != 0 && lf->len > 0 && lf->len <= AMUSANT_LONG_LEARN_MAX_PAYLOAD) {
            sp[0] = lf->proto;
            sp[1] = lf->len;
            memcpy(sp + 4, lf->bytes, lf->len);
        }
    }
#endif
    const size_t body = AMUSANT_STORE_IMAGE_BYTES - 4u;
    put32(out + body, amusant_store_crc32(out, body));
}

static bool all_zero(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (p[i]) {
            return false;
        }
    }
    return true;
}

amusant_status_t amusant_store_decode(const uint8_t *buf, size_t len, amusant_store_image_t *img)
{
    memset(img, 0, sizeof(*img));
    if (!buf || len < 8 || get32(buf) != AMUSANT_STORE_MAGIC) {
        return AMUSANT_INVALID;
    }
    if (buf[4] > AMUSANT_STORE_SCHEMA) {
        return AMUSANT_UNSUPPORTED; /* a newer image: never read or overwritten */
    }
#if CONFIG_AMUSANT_IR_LEARN_LONG
    const bool is_v1 = (buf[4] == 1u);
    const size_t expect_len = is_v1 ? AMUSANT_STORE_SCHEMA1_BYTES : AMUSANT_STORE_IMAGE_BYTES;
    const size_t body = expect_len - 4u;
    if (len != expect_len || (buf[4] != 1u && buf[4] != AMUSANT_STORE_SCHEMA) ||
        buf[5] != AMUSANT_STORE_RECORD_BYTES || buf[6] != AMUSANT_STORE_CAPACITY ||
        get32(buf + body) != amusant_store_crc32(buf, body)) {
        return AMUSANT_INVALID;
    }
#else
    const size_t body = AMUSANT_STORE_IMAGE_BYTES - 4u;
    if (len != AMUSANT_STORE_IMAGE_BYTES || buf[4] != AMUSANT_STORE_SCHEMA || buf[5] != AMUSANT_STORE_RECORD_BYTES ||
        buf[6] != AMUSANT_STORE_CAPACITY || get32(buf + body) != amusant_store_crc32(buf, body)) {
        return AMUSANT_INVALID;
    }
#endif
    uint8_t count = buf[7];
    uint32_t gen = get32(buf + 8);
    uint16_t next_id = get16(buf + 12);
    if (count > AMUSANT_STORE_CAPACITY || gen == 0 || next_id == 0 || get16(buf + 14) != 0) {
        return AMUSANT_INVALID;
    }
#if CONFIG_AMUSANT_IR_LEARN_LONG
    if (!is_v1) {
        const size_t slots_off = AMUSANT_STORE_HEADER_BYTES + AMUSANT_STORE_CAPACITY * AMUSANT_STORE_RECORD_BYTES;
        for (unsigned s = 0; s < AMUSANT_STORE_LONG_SLOTS; s++) {
            const uint8_t *sp = buf + slots_off + s * AMUSANT_STORE_LONG_SLOT_BYTES;
            if (all_zero(sp, AMUSANT_STORE_LONG_SLOT_BYTES)) {
                continue;
            }
            if (sp[2] != 0 || sp[3] != 0 || sp[1] > AMUSANT_LONG_LEARN_MAX_PAYLOAD ||
                !all_zero(sp + 4 + sp[1], AMUSANT_LONG_LEARN_MAX_PAYLOAD - sp[1]) ||
                amusant_learnlong_validate_bytes(sp[0], sp + 4, sp[1]) != AMUSANT_LEARNLONG_OK) {
                return AMUSANT_INVALID;
            }
            img->long_slot[s].proto = sp[0];
            img->long_slot[s].len = sp[1];
            memcpy(img->long_slot[s].bytes, sp + 4, sp[1]);
        }
    }
#endif
    for (unsigned i = 0; i < AMUSANT_STORE_CAPACITY; i++) {
        const uint8_t *p = buf + AMUSANT_STORE_HEADER_BYTES + i * AMUSANT_STORE_RECORD_BYTES;
        if (i >= count) {
            if (!all_zero(p, AMUSANT_STORE_RECORD_BYTES)) {
                return AMUSANT_INVALID; /* records are packed at the front */
            }
            continue;
        }
        amusant_store_record_t *r = &img->rec[i];
        r->id = get16(p);
        if (r->id == 0 || r->id >= next_id || (p[2] & ~FLAG_REMOTE) || p[3] == 0 ||
            !all_zero(p + 32, 4)) {
            return AMUSANT_INVALID;
        }
        r->remote_allowed = (p[2] & FLAG_REMOTE) != 0;
        r->frame.address = get16(p + 4);
        r->frame.command = p[6];
        r->frame.variant = p[7];
        /* An unknown kind byte, or a frame this firmware's codec does not accept (an unknown variant): only this record
         * is unusable. The 36-byte layout, id, flags and label stay checked, so a malformed image is still damaged. */
#if CONFIG_AMUSANT_IR_LEARN_LONG
        if (p[3] == PROTO_LONG_LEARNED && !is_v1) {
            r->kind = 0;
            uint8_t slot_id = (uint8_t)(r->frame.address & 0xFFu);
            uint8_t proto = (uint8_t)(r->frame.address >> 8);
            bool slot_ok = amusant_frame_is_long_learned(&r->frame) &&
                           slot_id >= 1u && slot_id <= AMUSANT_STORE_LONG_SLOTS &&
                           img->long_slot[slot_id - 1u].proto == proto &&
                           img->long_slot[slot_id - 1u].len == r->frame.command;
            r->unusable = !slot_ok;
        } else {
            r->kind = p[3] == PROTO_NEC ? 0 : p[3];
            r->unusable = r->kind != 0 || !amusant_frame_holdable(&r->frame) ||
                          r->frame.variant == AMUSANT_FRAME_LONG_LEARNED;
        }
#else
        r->kind = p[3] == PROTO_NEC ? 0 : p[3];
        r->unusable = r->kind != 0 || !amusant_frame_holdable(&r->frame);
#endif
        size_t ln = bounded_len((const char *)p + 8, AMUSANT_STORE_LABEL_MAX);
        memcpy(r->label, p + 8, ln);
        r->label[ln] = '\0';
        if (!amusant_store_label_valid(r->label) || !all_zero(p + 8 + ln, AMUSANT_STORE_LABEL_MAX - ln)) {
            return AMUSANT_INVALID;
        }
        for (unsigned k = 0; k < i; k++) {
            if (img->rec[k].id == r->id) {
                return AMUSANT_INVALID;
            }
        }
    }
    img->count = count;
    img->generation = gen;
    img->next_id = next_id;
    return AMUSANT_OK;
}

/* ------------------------------------------------------------ store */

void amusant_store_init(amusant_store_t *st, amusant_kv_port_t kv, amusant_lock_port_t ram, amusant_lock_port_t io)
{
    memset(st, 0, sizeof(*st));
    st->kv = kv;
    st->ram = ram;
    st->io = io;
    st->state = AMUSANT_STORE_UNLOADED;
    st->slot = -1;
}

static bool closed_state(amusant_store_state_t s)
{
    return s == AMUSANT_STORE_WIPED || s == AMUSANT_STORE_FAILED_CLOSED;
}

static void publish(amusant_store_t *st, amusant_store_state_t state, const amusant_store_image_t *img, int8_t slot)
{
    if (!st->ram.lock(st->ram.ctx)) {
        return; /* stays as it was: never READY with a stale image */
    }
    if (!closed_state(st->state)) { /* a wipe that started meanwhile wins */
        st->state = state;
        if (img) {
            st->img = *img;
        } else {
            memset(&st->img, 0, sizeof(st->img));
        }
        st->slot = slot;
        st->stats.records_unusable = 0;
        for (unsigned i = 0; i < st->img.count; i++) {
            st->stats.records_unusable += st->img.rec[i].unusable ? 1u : 0u;
        }
    }
    st->ram.unlock(st->ram.ctx);
}

amusant_store_state_t amusant_store_state(amusant_store_t *st)
{
    if (!st->ram.lock(st->ram.ctx)) {
        return AMUSANT_STORE_UNLOADED;
    }
    amusant_store_state_t s = st->state;
    st->ram.unlock(st->ram.ctx);
    return s;
}

typedef enum { SLOT_MISSING, SLOT_VALID, SLOT_INVALID, SLOT_NEWER, SLOT_IO } slot_read_t;

static slot_read_t read_slot(amusant_store_t *st, const char *key, amusant_store_image_t *img)
{
    size_t len = sizeof(st->buf);
    amusant_status_t r = st->kv.get(st->kv.ctx, key, st->buf, &len);
    if (r == AMUSANT_NOT_FOUND) {
        return SLOT_MISSING;
    }
    if (r != AMUSANT_OK) {
        /* A value larger than our image is damage, not a read error. */
        return r == AMUSANT_INVALID ? SLOT_INVALID : SLOT_IO;
    }
    amusant_status_t d = amusant_store_decode(st->buf, len, img);
    return d == AMUSANT_OK ? SLOT_VALID : d == AMUSANT_UNSUPPORTED ? SLOT_NEWER : SLOT_INVALID;
}

static bool key_gone(const amusant_kv_port_t *kv, const char *key)
{
    uint8_t one;
    size_t len = sizeof(one);
    return kv->get(kv->ctx, key, &one, &len) == AMUSANT_NOT_FOUND;
}

bool amusant_store_wipe_kv(const amusant_kv_port_t *kv)
{
    /* Tombstone first (best effort: a full NVS may refuse it; the erases free room). */
    const uint8_t mark = WIPE_MARK;
    if (kv->set(kv->ctx, AMUSANT_STORE_KEY_WIPE, &mark, 1) == AMUSANT_OK) {
        kv->commit(kv->ctx);
    }
    kv->erase(kv->ctx, AMUSANT_STORE_KEY_A);
    kv->erase(kv->ctx, AMUSANT_STORE_KEY_B);
    kv->commit(kv->ctx);
    bool gone = key_gone(kv, AMUSANT_STORE_KEY_A) && key_gone(kv, AMUSANT_STORE_KEY_B);
    if (gone) {
        /* Records are gone; a tombstone that stays only makes the next boot wipe an empty store again. */
        kv->erase(kv->ctx, AMUSANT_STORE_KEY_WIPE);
        kv->commit(kv->ctx);
    }
    return gone;
}

amusant_status_t amusant_store_load(amusant_store_t *st)
{
    amusant_store_state_t cur = amusant_store_state(st);
    if (cur == AMUSANT_STORE_READY) {
        return AMUSANT_OK;
    }
    if (closed_state(cur)) {
        return AMUSANT_DENIED;
    }
    if (!st->io.lock(st->io.ctx)) {
        return AMUSANT_BUSY;
    }
    st->stats.loads++;
    amusant_status_t ret;
    uint8_t mark;
    size_t mlen = sizeof(mark);
    amusant_status_t w = st->kv.get(st->kv.ctx, AMUSANT_STORE_KEY_WIPE, &mark, &mlen);
    if (w != AMUSANT_NOT_FOUND && w != AMUSANT_OK && w != AMUSANT_INVALID) {
        /* Cannot tell whether a wipe is owed: refuse (fail closed) without erasing anything; a later load retries. */
        publish(st, AMUSANT_STORE_IO_FAILED, NULL, -1);
        st->io.unlock(st->io.ctx);
        return AMUSANT_IO_ERROR;
    }
    if (w != AMUSANT_NOT_FOUND) {
        /* A wipe the last run left unfinished: finish it before any access. */
        bool ok = amusant_store_wipe_kv(&st->kv);
        if (!ok) {
            st->stats.wipe_failed++;
            if (st->ram.lock(st->ram.ctx)) {
                st->state = AMUSANT_STORE_FAILED_CLOSED;
                memset(&st->img, 0, sizeof(st->img));
                st->stats.records_unusable = 0;
                st->slot = -1;
                st->ram.unlock(st->ram.ctx);
            }
            st->io.unlock(st->io.ctx);
            return AMUSANT_DENIED;
        }
        memset(&st->work, 0, sizeof(st->work));
        st->work.next_id = 1;
        publish(st, AMUSANT_STORE_READY, &st->work, -1);
        st->io.unlock(st->io.ctx);
        return AMUSANT_OK;
    }
    slot_read_t ra = read_slot(st, AMUSANT_STORE_KEY_A, &st->work);
    slot_read_t rb = read_slot(st, AMUSANT_STORE_KEY_B, &st->work_b);
    st->stats.slot_invalid += (ra == SLOT_INVALID) + (rb == SLOT_INVALID);
    if (ra == SLOT_IO || rb == SLOT_IO) {
        publish(st, AMUSANT_STORE_IO_FAILED, NULL, -1);
        ret = AMUSANT_IO_ERROR;
    } else if (ra == SLOT_NEWER || rb == SLOT_NEWER) {
        publish(st, AMUSANT_STORE_INCOMPATIBLE, NULL, -1);
        ret = AMUSANT_UNSUPPORTED;
    } else if (ra == SLOT_VALID || rb == SLOT_VALID) {
        bool use_b = rb == SLOT_VALID && (ra != SLOT_VALID || (int32_t)(st->work_b.generation - st->work.generation) > 0);
        publish(st, AMUSANT_STORE_READY, use_b ? &st->work_b : &st->work, use_b ? 1 : 0);
        ret = AMUSANT_OK;
    } else if (ra == SLOT_INVALID || rb == SLOT_INVALID) {
        publish(st, AMUSANT_STORE_DAMAGED, NULL, -1);
        ret = AMUSANT_INVALID;
    } else {
        memset(&st->work, 0, sizeof(st->work));
        st->work.next_id = 1;
        publish(st, AMUSANT_STORE_READY, &st->work, -1); /* never written: empty */
        ret = AMUSANT_OK;
    }
    st->io.unlock(st->io.ctx);
    return ret;
}

size_t amusant_store_list(amusant_store_t *st, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state)
{
    if (!st->ram.lock(st->ram.ctx)) {
        if (state) {
            *state = AMUSANT_STORE_UNLOADED;
        }
        return 0;
    }
    size_t n = 0;
    if (state) {
        *state = st->state;
    }
    if (st->state == AMUSANT_STORE_READY) {
        for (unsigned i = 0; i < st->img.count && n < cap; i++) {
            const amusant_store_record_t *r = &st->img.rec[i];
            if (r->unusable) {
                continue; /* hidden: counted by amusant_store_unusable_count, never listed */
            }
            out[n].id = r->id;
            out[n].remote_allowed = r->remote_allowed;
            out[n].variant = r->frame.variant;
            memcpy(out[n].label, r->label, sizeof(out[n].label));
            n++;
        }
    }
    st->ram.unlock(st->ram.ctx);
    return n;
}

size_t amusant_store_unusable_count(amusant_store_t *st)
{
    size_t n = 0;
    if (!st->ram.lock(st->ram.ctx)) {
        return 0;
    }
    if (st->state == AMUSANT_STORE_READY) {
        for (unsigned i = 0; i < st->img.count; i++) {
            n += st->img.rec[i].unusable ? 1u : 0u;
        }
    }
    st->ram.unlock(st->ram.ctx);
    return n;
}

static int find(const amusant_store_image_t *img, uint16_t id)
{
    for (unsigned i = 0; i < img->count; i++) {
        if (img->rec[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

#if CONFIG_AMUSANT_IR_LEARN_LONG
typedef enum { OP_SAVE, OP_SAVE_LONG, OP_DELETE, OP_REMOTE } op_t;

static int find_free_long_slot(const amusant_store_image_t *img)
{
    for (unsigned s = 0; s < AMUSANT_STORE_LONG_SLOTS; s++) {
        if (img->long_slot[s].proto == 0) {
            return (int)s;
        }
    }
    return -1;
}
#else
typedef enum { OP_SAVE, OP_DELETE, OP_REMOTE } op_t;
#endif

/* io held. Copies the current image into st->work, applies op, commits. */
static amusant_status_t write_op(amusant_store_t *st, op_t op, const amusant_nec_frame_t *frame, const char *label,
                                 uint16_t id, bool allowed, uint16_t *out_id
#if CONFIG_AMUSANT_IR_LEARN_LONG
                                 , const amusant_learnlong_frame_t *lf
#endif
                                 )
{
    if (!st->ram.lock(st->ram.ctx)) {
        return AMUSANT_BUSY;
    }
    amusant_store_state_t state = st->state;
    int8_t slot = st->slot;
#if CONFIG_AMUSANT_IR_LEARN_LONG
    bool is_save = (op == OP_SAVE || op == OP_SAVE_LONG);
#else
    bool is_save = (op == OP_SAVE);
#endif
    if (state == AMUSANT_STORE_READY) {
        st->work = st->img;
    } else if (state == AMUSANT_STORE_DAMAGED && is_save && id == 0) {
        memset(&st->work, 0, sizeof(st->work)); /* nothing usable is left; a new save starts afresh */
        st->work.next_id = 1;
        slot = -1;
    }
    st->ram.unlock(st->ram.ctx);
    if (closed_state(state)) {
        return AMUSANT_DENIED;
    }
    if (state != AMUSANT_STORE_READY && !(state == AMUSANT_STORE_DAMAGED && is_save && id == 0)) {
        return state == AMUSANT_STORE_DAMAGED ? AMUSANT_NOT_FOUND : AMUSANT_UNAVAILABLE;
    }
    int at = id ? find(&st->work, id) : -1;
    if (id && (at < 0 || st->work.rec[at].unusable)) {
        return AMUSANT_NOT_FOUND; /* a hidden (unusable) record is never changed through the API */
    }
    if (op == OP_SAVE) {
        if (at < 0) {
            /* Full, or every ID of this owner used (IDs are never reused before a wipe; decode needs id < next_id). */
            if (st->work.count >= AMUSANT_STORE_CAPACITY || st->work.next_id >= AMUSANT_STORE_ID_MAX) {
                return AMUSANT_RESOURCE_LOW;
            }
            at = st->work.count++;
            amusant_store_record_t *r = &st->work.rec[at];
            memset(r, 0, sizeof(*r));
            r->id = st->work.next_id++;
            snprintf(r->label, sizeof(r->label), "IR %u", (unsigned)r->id);
        }
#if CONFIG_AMUSANT_IR_LEARN_LONG
        else if (st->work.rec[at].frame.variant == AMUSANT_FRAME_LONG_LEARNED) {
            uint8_t old_slot = (uint8_t)(st->work.rec[at].frame.address & 0xFFu);
            if (old_slot >= 1u && old_slot <= AMUSANT_STORE_LONG_SLOTS) {
                memset(&st->work.long_slot[old_slot - 1u], 0, sizeof(st->work.long_slot[0]));
            }
        }
#endif
        st->work.rec[at].frame = *frame;
        if (label) { /* validated by locked_write; a caller-chosen label names the record, a learned one keeps "IR <id>" */
            memset(st->work.rec[at].label, 0, sizeof(st->work.rec[at].label));
            memcpy(st->work.rec[at].label, label, bounded_len(label, AMUSANT_STORE_LABEL_MAX));
        }
        st->work.rec[at].remote_allowed = false; /* a new signal needs a new local approval */
        if (out_id) {
            *out_id = st->work.rec[at].id;
        }
#if CONFIG_AMUSANT_IR_LEARN_LONG
    } else if (op == OP_SAVE_LONG) {
        int ls = -1;
        if (at >= 0 && st->work.rec[at].frame.variant == AMUSANT_FRAME_LONG_LEARNED) {
            uint8_t old_slot = (uint8_t)(st->work.rec[at].frame.address & 0xFFu);
            if (old_slot >= 1u && old_slot <= AMUSANT_STORE_LONG_SLOTS) {
                ls = (int)(old_slot - 1u);
            }
        }
        if (ls < 0) {
            ls = find_free_long_slot(&st->work);
        }
        if (ls < 0) {
            return AMUSANT_RESOURCE_LOW; /* max 4 learned long records reached (req 4.17) */
        }
        if (at < 0) {
            if (st->work.count >= AMUSANT_STORE_CAPACITY || st->work.next_id >= AMUSANT_STORE_ID_MAX) {
                return AMUSANT_RESOURCE_LOW;
            }
            at = st->work.count++;
            amusant_store_record_t *r = &st->work.rec[at];
            memset(r, 0, sizeof(*r));
            r->id = st->work.next_id++;
            snprintf(r->label, sizeof(r->label), "AC %u", (unsigned)r->id);
        }
        memset(&st->work.long_slot[ls], 0, sizeof(st->work.long_slot[0]));
        st->work.long_slot[ls].proto = lf->proto;
        st->work.long_slot[ls].len = lf->len;
        memcpy(st->work.long_slot[ls].bytes, lf->bytes, lf->len);
        st->work.rec[at].frame = amusant_frame_make_long_learned(lf->proto, (uint8_t)(ls + 1), lf->len);
        st->work.rec[at].kind = 0;
        st->work.rec[at].unusable = false;
        if (label) {
            memset(st->work.rec[at].label, 0, sizeof(st->work.rec[at].label));
            memcpy(st->work.rec[at].label, label, bounded_len(label, AMUSANT_STORE_LABEL_MAX));
        }
        st->work.rec[at].remote_allowed = false;
        if (out_id) {
            *out_id = st->work.rec[at].id;
        }
#endif
    } else if (op == OP_DELETE) {
#if CONFIG_AMUSANT_IR_LEARN_LONG
        if (st->work.rec[at].frame.variant == AMUSANT_FRAME_LONG_LEARNED) {
            uint8_t old_slot = (uint8_t)(st->work.rec[at].frame.address & 0xFFu);
            if (old_slot >= 1u && old_slot <= AMUSANT_STORE_LONG_SLOTS) {
                memset(&st->work.long_slot[old_slot - 1u], 0, sizeof(st->work.long_slot[0]));
            }
        }
#endif
        memmove(&st->work.rec[at], &st->work.rec[at + 1], (size_t)(st->work.count - at - 1) * sizeof(st->work.rec[0]));
        st->work.count--;
        memset(&st->work.rec[st->work.count], 0, sizeof(st->work.rec[0]));
    } else {
        if (st->work.rec[at].remote_allowed == allowed) {
            return AMUSANT_OK; /* nothing to write */
        }
        st->work.rec[at].remote_allowed = allowed;
    }
    st->work.generation = st->work.generation + 1u ? st->work.generation + 1u : 1u;

    /* Commit into the slot that does not hold the current image. */
    int8_t target = slot == 0 ? 1 : 0;
    const char *key = target ? AMUSANT_STORE_KEY_B : AMUSANT_STORE_KEY_A;
    amusant_store_encode(&st->work, st->buf);
    size_t need = amusant_store_nvs_entries(AMUSANT_STORE_IMAGE_BYTES) + (slot < 0 ? 1u : 0u); /* + namespace */
    amusant_status_t r = st->kv.budget(st->kv.ctx, need);
    if (r != AMUSANT_OK) {
        st->stats.budget_refused++;
        return AMUSANT_RESOURCE_LOW;
    }
    r = st->kv.set(st->kv.ctx, key, st->buf, AMUSANT_STORE_IMAGE_BYTES);
    if (r == AMUSANT_OK) {
        r = st->kv.commit(st->kv.ctx);
    }
    if (r == AMUSANT_OK) {
        size_t len = sizeof(st->vbuf);
        r = st->kv.get(st->kv.ctx, key, st->vbuf, &len);
        if (r == AMUSANT_OK && (len != AMUSANT_STORE_IMAGE_BYTES || memcmp(st->buf, st->vbuf, len) != 0)) {
            r = AMUSANT_IO_ERROR; /* read-back differs: the old slot stays current */
        }
    }
    if (r != AMUSANT_OK) {
        st->stats.commit_failed++;
        return r == AMUSANT_RESOURCE_LOW ? AMUSANT_RESOURCE_LOW : AMUSANT_IO_ERROR;
    }
    st->stats.commits++;
    publish(st, AMUSANT_STORE_READY, &st->work, target);
    return amusant_store_state(st) == AMUSANT_STORE_READY ? AMUSANT_OK : AMUSANT_DENIED;
}

static amusant_status_t locked_write(amusant_store_t *st, amusant_source_t source, bool confirmed, op_t op,
                                     const amusant_nec_frame_t *frame, const char *label, uint16_t id, bool allowed, uint16_t *out_id
#if CONFIG_AMUSANT_IR_LEARN_LONG
                                     , const amusant_learnlong_frame_t *lf
#endif
                                     )
{
    if (source != AMUSANT_SRC_LOCAL_UI || !confirmed) {
        st->stats.denied++;
        return AMUSANT_DENIED; /* only the owner's confirmed local action writes */
    }
#if CONFIG_AMUSANT_IR_LEARN_LONG
    if (op == OP_SAVE && (!frame || !amusant_frame_holdable(frame) || frame->variant == AMUSANT_FRAME_LONG_LEARNED)) {
        return AMUSANT_INVALID;
    }
    if (op == OP_SAVE_LONG && (!lf || amusant_learnlong_validate_bytes(lf->proto, lf->bytes, lf->len) != AMUSANT_LEARNLONG_OK)) {
        return AMUSANT_INVALID;
    }
    if ((op == OP_DELETE || op == OP_REMOTE) && id == 0) {
        return AMUSANT_INVALID;
    }
#else
    if ((op == OP_SAVE && (!frame || !amusant_frame_holdable(frame))) || (op != OP_SAVE && id == 0)) {
        return AMUSANT_INVALID;
    }
#endif
    if (label && !amusant_store_label_valid(label)) {
        return AMUSANT_INVALID;
    }
    if (!st->io.lock(st->io.ctx)) {
        return AMUSANT_BUSY;
    }
#if CONFIG_AMUSANT_IR_LEARN_LONG
    amusant_status_t r = write_op(st, op, frame, label, id, allowed, out_id, lf);
#else
    amusant_status_t r = write_op(st, op, frame, label, id, allowed, out_id);
#endif
    st->io.unlock(st->io.ctx);
    return r;
}

amusant_status_t amusant_store_save(amusant_store_t *st, amusant_source_t source, bool confirmed,
                                    const amusant_nec_frame_t *frame, uint16_t replace_id, uint16_t *out_id)
{
#if CONFIG_AMUSANT_IR_LEARN_LONG
    return locked_write(st, source, confirmed, OP_SAVE, frame, NULL, replace_id, false, out_id, NULL);
#else
    return locked_write(st, source, confirmed, OP_SAVE, frame, NULL, replace_id, false, out_id);
#endif
}
amusant_status_t amusant_store_save_labeled(amusant_store_t *st, amusant_source_t source, bool confirmed,
                                            const amusant_nec_frame_t *frame, const char *label, uint16_t replace_id,
                                            uint16_t *out_id)
{
#if CONFIG_AMUSANT_IR_LEARN_LONG
    return locked_write(st, source, confirmed, OP_SAVE, frame, label, replace_id, false, out_id, NULL);
#else
    return locked_write(st, source, confirmed, OP_SAVE, frame, label, replace_id, false, out_id);
#endif
}
#if CONFIG_AMUSANT_IR_LEARN_LONG
amusant_status_t amusant_store_save_long(amusant_store_t *st, amusant_source_t source, bool confirmed,
                                         const amusant_learnlong_frame_t *lf, const char *label, uint16_t replace_id,
                                         uint16_t *out_id)
{
    return locked_write(st, source, confirmed, OP_SAVE_LONG, NULL, label, replace_id, false, out_id, lf);
}
amusant_status_t amusant_store_read_long(amusant_store_t *st, const char *record_id, amusant_source_t source,
                                         amusant_learnlong_frame_t *out)
{
    if (!st || !out) {
        return AMUSANT_INVALID;
    }
    memset(out, 0, sizeof(*out));
    uint16_t id = amusant_store_parse_id(record_id);
    if (!id) {
        return AMUSANT_NOT_FOUND;
    }
    if (!st->ram.lock(st->ram.ctx)) {
        return AMUSANT_BUSY;
    }
    amusant_status_t r;
    int at;
    if (closed_state(st->state)) {
        r = AMUSANT_DENIED;
    } else if (st->state != AMUSANT_STORE_READY) {
        r = AMUSANT_UNAVAILABLE;
    } else if ((at = find(&st->img, id)) < 0 || st->img.rec[at].unusable) {
        r = AMUSANT_NOT_FOUND;
    } else if (source != AMUSANT_SRC_LOCAL_UI && source != AMUSANT_SRC_BENCH &&
               !(source == AMUSANT_SRC_MUSE && st->img.rec[at].remote_allowed)) {
        r = AMUSANT_DENIED;
    } else if (!amusant_frame_is_long_learned(&st->img.rec[at].frame)) {
        r = AMUSANT_INVALID;
    } else {
        uint8_t slot_id = (uint8_t)(st->img.rec[at].frame.address & 0xFFu);
        uint8_t proto = (uint8_t)(st->img.rec[at].frame.address >> 8);
        if (slot_id >= 1u && slot_id <= AMUSANT_STORE_LONG_SLOTS &&
            st->img.long_slot[slot_id - 1u].proto == proto &&
            st->img.long_slot[slot_id - 1u].len == st->img.rec[at].frame.command) {
            *out = st->img.long_slot[slot_id - 1u];
            r = AMUSANT_OK;
        } else {
            r = AMUSANT_NOT_FOUND;
        }
    }
    st->ram.unlock(st->ram.ctx);
    return r;
}
bool amusant_store_load_long_slot(amusant_store_t *st, uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out)
{
    if (!st || !out || slot_id < 1u || slot_id > AMUSANT_STORE_LONG_SLOTS) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (!st->ram.lock(st->ram.ctx)) {
        return false;
    }
    bool ok = false;
    if (st->state == AMUSANT_STORE_READY) {
        const amusant_learnlong_frame_t *lf = &st->img.long_slot[slot_id - 1u];
        if (lf->proto == proto && lf->len > 0 && lf->len <= AMUSANT_LONG_LEARN_MAX_PAYLOAD) {
            *out = *lf;
            ok = true;
        }
    }
    st->ram.unlock(st->ram.ctx);
    return ok;
}
#endif

amusant_status_t amusant_store_delete(amusant_store_t *st, amusant_source_t source, bool confirmed, uint16_t id)
{
#if CONFIG_AMUSANT_IR_LEARN_LONG
    return locked_write(st, source, confirmed, OP_DELETE, NULL, NULL, id, false, NULL, NULL);
#else
    return locked_write(st, source, confirmed, OP_DELETE, NULL, NULL, id, false, NULL);
#endif
}

amusant_status_t amusant_store_set_remote(amusant_store_t *st, amusant_source_t source, bool confirmed, uint16_t id,
                                          bool allowed)
{
#if CONFIG_AMUSANT_IR_LEARN_LONG
    return locked_write(st, source, confirmed, OP_REMOTE, NULL, NULL, id, allowed, NULL, NULL);
#else
    return locked_write(st, source, confirmed, OP_REMOTE, NULL, NULL, id, allowed, NULL);
#endif
}

amusant_status_t amusant_store_resolve(void *ctx, const char *record_id, amusant_source_t source,
                                       amusant_nec_frame_t *out)
{
    amusant_store_t *st = ctx;
    uint16_t id = amusant_store_parse_id(record_id);
    if (!id) {
        return AMUSANT_NOT_FOUND; /* not a store ID ("bench", "preview" belong to other resolvers) */
    }
    if (!st->ram.lock(st->ram.ctx)) {
        return AMUSANT_BUSY;
    }
    amusant_status_t r;
    int at;
    if (closed_state(st->state)) {
        r = AMUSANT_DENIED;
    } else if (st->state != AMUSANT_STORE_READY) {
        r = AMUSANT_UNAVAILABLE;
    } else if ((at = find(&st->img, id)) < 0 || st->img.rec[at].unusable) {
        r = AMUSANT_NOT_FOUND;
#if AMUSANT_IR_SENDCAP
    } else if (source != AMUSANT_SRC_LOCAL_UI && source != AMUSANT_SRC_BENCH &&
               !(source == AMUSANT_SRC_MUSE && st->img.rec[at].remote_allowed)) {
        /* the wired bench may name a stored record for the send-and-capture step (it reads the record, nothing else; the
         * bench word's plain send names only its own RAM frame and never reaches a stored one) */
        r = AMUSANT_DENIED;
#else
    } else if (source != AMUSANT_SRC_LOCAL_UI && !(source == AMUSANT_SRC_MUSE && st->img.rec[at].remote_allowed)) {
        r = AMUSANT_DENIED;
#endif
    } else if (!amusant_frame_holdable(&st->img.rec[at].frame)) {
        r = AMUSANT_INVALID;
    } else {
        *out = st->img.rec[at].frame;
        r = AMUSANT_OK;
    }
    st->ram.unlock(st->ram.ctx);
    return r;
}

bool amusant_store_owner_wipe(amusant_store_t *st)
{
    /* Refused from this moment on, even if the lock cannot be had (fail closed). */
    bool locked = st->ram.lock(st->ram.ctx);
    st->state = AMUSANT_STORE_FAILED_CLOSED;
    memset(&st->img, 0, sizeof(st->img));
    st->stats.records_unusable = 0;
    st->slot = -1;
    if (locked) {
        st->ram.unlock(st->ram.ctx);
    }
    bool ok = false;
    if (st->io.lock(st->io.ctx)) { /* waits for a commit under way */
        ok = amusant_store_wipe_kv(&st->kv);
        st->io.unlock(st->io.ctx);
    }
    st->stats.wipes++;
    if (!ok) {
        st->stats.wipe_failed++;
    }
    locked = st->ram.lock(st->ram.ctx);
    st->state = ok ? AMUSANT_STORE_WIPED : AMUSANT_STORE_FAILED_CLOSED;
    if (locked) {
        st->ram.unlock(st->ram.ctx);
    }
    return ok;
}

void amusant_store_run_job(amusant_store_t *st, const amusant_store_job_t *job, amusant_store_job_result_t *res)
{
    memset(res, 0, sizeof(*res));
    res->id = job->id;
    res->kind = job->kind;
    res->record = job->record;
    switch (job->kind) {
    case AMUSANT_STORE_JOB_LOAD:
        res->status = amusant_store_load(st);
        break;
    case AMUSANT_STORE_JOB_SAVE:
#if CONFIG_AMUSANT_IR_LEARN_LONG
        if (job->is_long) {
            res->status = amusant_store_save_long(st, job->source, job->confirmed, &job->long_frame,
                                                  job->label[0] ? job->label : NULL, job->record, &res->record);
            break;
        }
#endif
        res->status = amusant_store_save_labeled(st, job->source, job->confirmed, &job->frame,
                                                 job->label[0] ? job->label : NULL, job->record, &res->record);
        break;
    case AMUSANT_STORE_JOB_DELETE:
        res->status = amusant_store_delete(st, job->source, job->confirmed, job->record);
        break;
    case AMUSANT_STORE_JOB_SET_REMOTE:
        res->status = amusant_store_set_remote(st, job->source, job->confirmed, job->record, job->remote_allowed);
        break;
    default:
        res->status = AMUSANT_INVALID;
        break;
    }
}
