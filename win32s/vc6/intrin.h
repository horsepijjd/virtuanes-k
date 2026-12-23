/* The compiler intrinsics used by 1.39N that VC6 does not provide.
   The interlocked operations use lock-prefixed i486 instructions, so they
   do not depend on the kernel32 exports that Windows 95 lacks. */
#ifndef ZSNES_VC6_INTRIN_H
#define ZSNES_VC6_INTRIN_H

static __inline long zsnes_vc6_exchange_add(volatile long *target, long value)
{
    __asm {
        mov ecx,target
        mov eax,value
        lock xadd [ecx],eax
        mov value,eax
    }
    return value;
}

static __inline long zsnes_vc6_compare_exchange(volatile long *target, long value, long expected)
{
    __asm {
        mov ecx,target
        mov edx,value
        mov eax,expected
        lock cmpxchg [ecx],edx
        mov expected,eax
    }
    return expected;
}

static __inline long zsnes_vc6_exchange(volatile long *target, long value)
{
    __asm {
        mov ecx,target
        mov eax,value
        xchg [ecx],eax
        mov value,eax
    }
    return value;
}

static __inline long zsnes_vc6_or(volatile long *target, long value)
{
    long previous;
    do previous = *target;
    while (zsnes_vc6_compare_exchange(target, previous | value, previous) != previous);
    return previous;
}

/* The VC6 headers declare these with PVOID or non-volatile parameters. */
#define _InterlockedExchangeAdd zsnes_vc6_exchange_add
#define InterlockedOrAcquire zsnes_vc6_or
#define InterlockedCompareExchange zsnes_vc6_compare_exchange
#define InterlockedExchange zsnes_vc6_exchange

/* CPUID and RDTSC through emitted opcodes, which VC6 before the Processor
   Pack does not assemble. The caller checks that CPUID is available. */
static __inline void __cpuid(int info[4], int leaf)
{
    __asm {
        push ebx
        push esi
        mov eax,leaf
        xor ecx,ecx
        _emit 0x0f
        _emit 0xa2
        mov esi,info
        mov [esi],eax
        mov [esi+4],ebx
        mov [esi+8],ecx
        mov [esi+12],edx
        pop esi
        pop ebx
    }
}

static __inline unsigned __int64 __rdtsc(void)
{
    unsigned long lower, upper;
    __asm {
        _emit 0x0f
        _emit 0x31
        mov lower,eax
        mov upper,edx
    }
    return ((unsigned __int64)upper << 32) | lower;
}

/* RDRAND EAX. The caller checks CPUID.1:ECX[30] first. */
static __inline int _rdrand32_step(unsigned int *value)
{
    unsigned int result;
    unsigned char ok;
    __asm {
        _emit 0x0f
        _emit 0xc7
        _emit 0xf0
        setc ok
        mov result,eax
    }
    *value = result;
    return ok;
}

#endif
