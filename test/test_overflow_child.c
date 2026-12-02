#include "meng.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

/* Voluntary exit codes are kept outside the POSIX signal range (1-31)
 * so a parent never confuses SIGBUS (10 on macOS) with create failure. */
#define MENG_OVERFLOW_EXIT_CREATE_FAILED 70
#define MENG_OVERFLOW_EXIT_RETURNED      80

#ifdef __GNUC__
__attribute__((noinline))
#endif
static void eat(meng * m, void * arg, size_t argsize);

#ifdef __GNUC__
__attribute__((noinline))
#endif
static void eat(meng * m, void * arg, size_t argsize)
{
    volatile unsigned char buf[1024];
    size_t i;
    void (*next)(meng *, void *, size_t);

    for (i = 0; i < sizeof(buf); i++)
        buf[i] = (unsigned char)i;

    next = eat;
    next(m, arg, argsize);

    if (buf[0] == 0xFF)
        meng_yield(m);
}

int main(void)
{
    meng * m;

#ifdef _WIN32
    /* Avoid a blocking Windows error dialog if the guard page faults. */
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#else
    alarm(5);
#endif

    m = meng_create(eat, MENG_MIN_STACK_SIZE, NULL, 0);
    if (m == NULL) {
        fprintf(stderr, "libmeng overflow child: meng_create failed\n");
        return MENG_OVERFLOW_EXIT_CREATE_FAILED;
    }

    meng_run(m);

    fprintf(stderr, "libmeng overflow child: unexpectedly returned\n");
    meng_delete(m);
    return MENG_OVERFLOW_EXIT_RETURNED;
}
