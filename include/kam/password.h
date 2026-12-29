#ifndef KAM_PASSWORD_H
#define KAM_PASSWORD_H

/* Password rules shared by the UEFI and the BIOS path. tools/mkpasswd.py
 * refuses values outside these limits. */

#include "types.h"
#include "asker.h"
#include "config.h"
#include "sha256.h"

#define KAM_PW_CHARS 64u /* 63 characters and a spare byte */
#define KAM_PW_TRIES 3

/* Put one typed key into the line. 1 = the line changed by a character. */
static inline int kam_password_key_in(char *pw, kam_usize *len, kam_u32 key) {
    if (key == '\b' && *len > 0)
        (*len)--;
    if (key < 32 || key > 126 || *len + 1 >= KAM_PW_CHARS)
        return 0;
    pw[(*len)++] = (char)key;
    return 1;
}

/* SHA-256(salt + pw) against the KAM.INI hash, constant-time compare. */
static inline int kam_password_ok(const kam_config_t *cfg, const char *pw,
                                  kam_usize len) {
    kam_u8 salted[KAM_SALT_CHARS + KAM_PW_CHARS];
    kam_u8 digest[32];
    kam_usize n = 0, i;
    while (n + 1 < KAM_SALT_CHARS && cfg->pw_salt[n]) {
        salted[n] = (kam_u8)cfg->pw_salt[n];
        n++;
    }
    for (i = 0; i < len; i++)
        salted[n++] = (kam_u8)pw[i];
    kam_sha256_once(salted, n, digest);
    kam_wipe(salted, sizeof(salted));
    return kam_ct_eq(digest, cfg->pw_hash, 32);
}

/* Ask for the password of KAM.INI. 0 = every try was wrong. */
int kam_password_ask(const kam_config_t *cfg, const kam_asker_t *a);

#endif
