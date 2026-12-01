#include "rfid_tags.h"

#include <stdio.h>
#include <string.h>

void rfid_tags_forget(rfid_tags_t *t)
{
    memset(t, 0, sizeof(*t));
}

bool rfid_tags_known(const rfid_tags_t *t, rfid_tag_t tag)
{
    return tag > RFID_TAG_DESCONOCIDA && tag < RFID_TAG_COUNT && t->uid[tag].len > 0;
}

bool rfid_uid_equal(const rfid_uid_t *a, const rfid_uid_t *b)
{
    return a->len == b->len && memcmp(a->bytes, b->bytes, a->len) == 0;
}

rfid_tag_t rfid_tags_identify(rfid_tags_t *t, const rfid_uid_t *uid, bool *learned)
{
    *learned = false;
    if (uid->len == 0 || uid->len > RFID_UID_MAX) {
        return RFID_TAG_DESCONOCIDA;
    }
    for (rfid_tag_t tag = RFID_TAG_EXTERIOR; tag < RFID_TAG_COUNT; tag++) {
        if (rfid_tags_known(t, tag) && rfid_uid_equal(&t->uid[tag], uid)) {
            return tag;
        }
    }
    for (rfid_tag_t tag = RFID_TAG_EXTERIOR; tag < RFID_TAG_COUNT; tag++) {
        if (!rfid_tags_known(t, tag)) {
            t->uid[tag] = *uid;
            *learned = true;
            return tag;
        }
    }
    return RFID_TAG_DESCONOCIDA;
}

const char *rfid_tag_name(rfid_tag_t tag)
{
    switch (tag) {
    case RFID_TAG_EXTERIOR:
        return "EXTERIOR";
    case RFID_TAG_INTERIOR:
        return "INTERIOR";
    default:
        return "DESCONOCIDA";
    }
}

bool rfid_uid_to_str(const rfid_uid_t *uid, char sep, char *buf, size_t len)
{
    if (len == 0) {
        return false;
    }
    buf[0] = '\0';
    size_t pos = 0;
    for (uint8_t i = 0; i < uid->len && i < RFID_UID_MAX; i++) {
        size_t need = 2 + (sep && i > 0 ? 1 : 0);
        if (pos + need >= len) {
            buf[0] = '\0';
            return false;
        }
        if (sep && i > 0) {
            buf[pos++] = sep;
        }
        snprintf(buf + pos, len - pos, "%02X", uid->bytes[i]);
        pos += 2;
    }
    return true;
}
