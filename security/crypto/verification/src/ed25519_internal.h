/*
 * ============================================================
 * ed25519_internal.h — PRIVATE curve interface
 * ============================================================
 *
 * NOT a public header. This is the seam between the two halves of
 * the Ed25519 implementation:
 *
 *   security/src/ed25519.c          verification (boot path)
 *   security-host/src/ed25519_sign.c signing (host path)
 *
 * Both need the same field/group arithmetic. To avoid maintaining
 * two copies of tested crypto, the primitives below are compiled
 * once in ed25519.c (with external linkage, not `static`) and the
 * host-only signing TU links against them.
 *
 * The SIGNING entry point (ed25519_sign) and the base-point
 * single-scalar path (ge_scalarmult_base) are deliberately NOT
 * declared here and live only in the host TU, so they can never be
 * referenced by a boot-linked translation unit.
 *
 * This header is never installed as public API and is only on the
 * include path of the two TUs above.
 * ============================================================
 */

#ifndef NEB_ED25519_INTERNAL_H
#define NEB_ED25519_INTERNAL_H

#include <stdint.h>
#include <stddef.h>

/* ============================================================
 * Field Element: fe = int32_t[10]
 * Represents element of GF(2^255-19) in radix-2^25.5
 * ============================================================ */
typedef int32_t fe[10];

/* ============================================================
 * Group Element Types
 * ============================================================ */
typedef struct { fe X; fe Y; fe Z; } ge_p2;
typedef struct { fe X; fe Y; fe Z; fe T; } ge_p3;
typedef struct { fe X; fe Y; fe Z; fe T; } ge_p1p1;
typedef struct { fe yplusx; fe yminusx; fe xy2d; } ge_precomp;
typedef struct { fe YplusX; fe YminusX; fe Z; fe T2d; } ge_cached;

/* ============================================================
 * Field operations shared by verify and sign
 * ============================================================ */
void fe_0(fe h);
void fe_1(fe h);
void fe_copy(fe h, const fe f);
void fe_neg(fe h, const fe f);
void fe_tobytes(unsigned char *s, const fe h);
void fe_invert(fe out, const fe z);
void fe_mul(fe h, const fe f, const fe g);
int  fe_isnegative(const fe f);

/* ============================================================
 * Group operations shared by verify and sign
 * ============================================================ */
void ge_madd(ge_p1p1 *r, const ge_p3 *p, const ge_precomp *q);
void ge_p1p1_to_p3(ge_p3 *r, const ge_p1p1 *p);
void ge_p1p1_to_p2(ge_p2 *r, const ge_p1p1 *p);
void ge_p3_dbl(ge_p1p1 *r, const ge_p3 *p);
void ge_p2_dbl(ge_p1p1 *r, const ge_p2 *p);

/* ============================================================
 * Scalar reduction (mod L) — shared
 * ============================================================ */
void sc_reduce_ref(unsigned char *s);

#endif /* NEB_ED25519_INTERNAL_H */
