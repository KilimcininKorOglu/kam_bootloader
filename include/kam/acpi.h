#ifndef KAM_ACPI_H
#define KAM_ACPI_H

/* Find the serial port of the machine in the ACPI tables: RSDP -> XSDT ->
 * SPCR (Serial Port Console Redirection). Fields are read bytewise,
 * because the tables give no alignment. */

#include "types.h"

#define KAM_ACPI_HEADER 36u        /* common table header */
#define KAM_ACPI_TABLE_MAX 65536u  /* sanity cap on the XSDT size */

static inline kam_u64 kam_acpi_read(const kam_u8 *p, kam_usize bytes) {
    kam_u64 v = 0;
    while (bytes > 0)
        v = (v << 8) | p[--bytes];
    return v;
}

static inline int kam_acpi_is(const kam_u8 *p, const char *sig) {
    for (; *sig; sig++, p++) {
        if (*p != (kam_u8)*sig)
            return 0;
    }
    return 1;
}

/* Table with the given signature, or 0. */
static inline const kam_u8 *kam_acpi_find(const kam_u8 *rsdp,
                                          const char *sig) {
    const kam_u8 *xsdt;
    kam_u64 len, off;
    if (!kam_acpi_is(rsdp, "RSD PTR ") || rsdp[15] < 2)
        return 0;
    xsdt = (const kam_u8 *)(kam_usize)kam_acpi_read(rsdp + 24, 8);
    if (!xsdt || !kam_acpi_is(xsdt, "XSDT"))
        return 0;
    len = kam_acpi_read(xsdt + 4, 4);
    if (len > KAM_ACPI_TABLE_MAX)
        return 0;
    for (off = KAM_ACPI_HEADER; off + 8 <= len; off += 8) {
        const kam_u8 *t =
            (const kam_u8 *)(kam_usize)kam_acpi_read(xsdt + off, 8);
        if (t && kam_acpi_is(t, sig))
            return t;
    }
    return 0;
}

/* Address of a UART with the PL011 data and flag registers, or 0. Types
 * from the DBG2 table: 3 = PL011, 0xD and 0xE = SBSA generic UART. */
static inline kam_u64 kam_acpi_pl011(const kam_u8 *rsdp) {
    const kam_u8 *t = kam_acpi_find(rsdp, "SPCR");
    if (!t || kam_acpi_read(t + 4, 4) < 52)
        return 0;
    if (t[36] != 3 && t[36] != 0xD && t[36] != 0xE)
        return 0;
    if (t[40] != 0) /* not in system memory */
        return 0;
    return kam_acpi_read(t + 44, 8);
}

#endif
