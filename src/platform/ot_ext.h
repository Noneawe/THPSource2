/* The type the x87 emulation computes in. Default: long double (the x87 80-bit type on x86). OPENTONY_MATH_DOUBLE: plain double,
   for CPUs without x87 (on aarch64 long double is a 128-bit type done in software). Results can then differ from retail's in the last bits. */
#pragma once
#ifdef __cplusplus
#ifdef OPENTONY_MATH_DOUBLE
using ot_ext = double;
#define OT_L(x) x
#else
using ot_ext = long double;
#define OT_L(x) x##L
#endif
#if (defined(__x86_64__) || defined(__i386__)) && !defined(OPENTONY_MATH_DOUBLE)
#define OT_HAS_X87 1
#endif
#endif

#ifdef __cplusplus
// "<prefix><8 hex digits>" without printf: the name every engine / vtable call is reported by is made on each call
template <unsigned N>
inline void ot_hex_name(char (&out)[N], const char* prefix, unsigned address) {
    char* at = out;
    while (*prefix != '\0') *at++ = *prefix++;
    for (int shift = 28; shift >= 0; shift -= 4) *at++ = "0123456789abcdef"[(address >> shift) & 15u];
    *at = '\0';
}
#endif
