#include <stdint.h>

/* call0 helpers: the toolchain's libgcc uses the windowed ABI. */
uint64_t __ashldi3(uint64_t a, int n)
{
    while (n-- > 0) a <<= 1;
    return a;
}

uint64_t __lshrdi3(uint64_t a, int n)
{
    while (n-- > 0) a >>= 1;
    return a;
}

int64_t __ashrdi3(int64_t a, int n)
{
    while (n-- > 0) a >>= 1;
    return a;
}

int __ctzdi2(uint64_t a)
{
    if (!a) return 64;
    int n = 0;
    while (!(a & 1)) { ++n; a >>= 1; }
    return n;
}

int __popcountdi2(uint64_t a)
{
    int n = 0;
    while (a) { ++n; a &= a - 1; }
    return n;
}

int __popcountsi2(uint32_t a) { return __popcountdi2(a); }

static uint64_t divide(uint64_t a, uint64_t b, int remainder)
{
    uint64_t bit = 1, quotient = 0;
    if (!b) return 0;
    while (b <= (a >> 1)) { b <<= 1; bit <<= 1; }
    while (bit) {
        if (a >= b) { a -= b; quotient |= bit; }
        bit >>= 1;
        b >>= 1;
    }
    return remainder ? a : quotient;
}

uint64_t __udivdi3(uint64_t a, uint64_t b) { return divide(a, b, 0); }
uint64_t __umoddi3(uint64_t a, uint64_t b) { return divide(a, b, 1); }
static uint64_t magnitude(int64_t x) { return x < 0 ? -(uint64_t)x : (uint64_t)x; }

int64_t __divdi3(int64_t a, int64_t b)
{
    uint64_t q = divide(magnitude(a), magnitude(b), 0);
    return (a < 0) != (b < 0) ? -q : q;
}

int64_t __moddi3(int64_t a, int64_t b)
{
    uint64_t r = divide(magnitude(a), magnitude(b), 1);
    return a < 0 ? -r : r;
}
