// 128-bit division for wowbox64.dll: the compiler calls these, and the NDK only has them for Android.
typedef unsigned __int128 u128;
typedef __int128 s128;

u128 __udivti3(u128 number, u128 divisor) {
    if (!(number >> 64) && !(divisor >> 64)) return (unsigned long long)number / (unsigned long long)divisor;
    u128 quotient = 0, rest = 0;
    for (int bit = 127; bit >= 0; bit--) {
        int carry = rest >> 127;
        rest = rest << 1 | (number >> bit & 1);
        quotient <<= 1;
        if (carry || rest >= divisor) {
            rest -= divisor;
            quotient |= 1;
        }
    }
    return quotient;
}

s128 __divti3(s128 number, s128 divisor) {
    u128 a = number < 0 ? -(u128)number : (u128)number, b = divisor < 0 ? -(u128)divisor : (u128)divisor;
    u128 quotient = __udivti3(a, b);
    return (number < 0) != (divisor < 0) ? -quotient : quotient;
}
