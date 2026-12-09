/* m_fixed.c -- LDoom: Doom's fixed-point arithmetic (m_fixed.h), replaces id's m_fixed.c */
/* */
/* id's FixedDiv2 divides in double precision; the CPU has no floating point, so the division */
/* is done in 64-bit integers (the same result, as in later Doom ports). */
#include <stdint.h>
#include <stdlib.h>
/* Doom's headers */
#include "doomtype.h"
#include "i_system.h"
#include "m_fixed.h"

/* the overflow test's shift */
#define OVF_SHIFT 14

/* a * b, 16.16 */
fixed_t FixedMul(fixed_t i32_a, fixed_t i32_b)
{
/* local variables */
    int64_t i64_product;

/* start values */
    i64_product = ((int64_t)i32_a * (int64_t)i32_b) >> FRACBITS;
    return (fixed_t)i64_product;
}

/* a / b, 16.16; the largest value of the right sign when the quotient does not fit */
fixed_t FixedDiv(fixed_t i32_a, fixed_t i32_b)
{
/* local variables */
    fixed_t i32_result;

/* start values */
    i32_result = 0;
    if ((abs(i32_a) >> OVF_SHIFT) >= abs(i32_b))
    {
        i32_result = ((i32_a ^ i32_b) < 0) ? MININT : MAXINT;
    }
/* an overflow: the largest value of the right sign */
    else
    {
        i32_result = FixedDiv2(i32_a, i32_b);
    }
    return i32_result;
}

/* a / b, 16.16, without the overflow test */
fixed_t FixedDiv2(fixed_t i32_a, fixed_t i32_b)
{
/* local variables */
    int64_t i64_quotient;

/* start values */
    i64_quotient = 0;
    if (i32_b == 0)
    {
        I_Error("FixedDiv: divide by zero");
    }
/* division by zero cannot be answered */
    else
    {
        i64_quotient = ((int64_t)i32_a << FRACBITS) / (int64_t)i32_b;
    }
    return (fixed_t)i64_quotient;
}
