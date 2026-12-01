#include "meng.h"
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
#include <unistd.h>
#endif

static void eat(meng * m, void * arg, size_t argsize);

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

#ifndef _WIN32
    alarm(5);
#endif

    m = meng_create(eat, MENG_MIN_STACK_SIZE, NULL, 0);
    if (m == NULL)
        return 10;

    meng_run(m);

    fprintf(stderr, "libmeng overflow child: unexpectedly returned\n");
    meng_delete(m);
    return 20;
}
