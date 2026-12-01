#include "meng.h"
#include <stdio.h>
#include <stdlib.h>

static int g_steps = 0;

static void worker(meng * m, void * arg, size_t argsize)
{
    int * p;

    (void)argsize;
    p = (int *)arg;
    g_steps += *p;
    meng_yield(m);
    g_steps += *p;
}

int main(void)
{
    int v = 7;
    meng * m;

    if (meng_create(NULL, 0, NULL, 0) != NULL)
        return 1;

    m = meng_create(worker, 16 * 1024, &v, sizeof(v));
    if (m == NULL)
        return 2;
    if (meng_end(m))
        return 3;
    if (meng_get_stack_size(m) < 16 * 1024)
        return 4;
    if (meng_get_arg_size(m) != sizeof(v))
        return 5;
    if (meng_get_arg(m) == NULL || meng_get_arg(m) == &v)
        return 6;

    meng_run(m);
    if (g_steps != 7 || meng_end(m))
        return 7;

    meng_run(m);
    if (g_steps != 14 || !meng_end(m))
        return 8;

    meng_run(m);
    if (!meng_end(m))
        return 9;

    meng_delete(m);
    meng_delete(NULL);
    meng_run(NULL);
    meng_yield(NULL);
    if (meng_running() != NULL)
        return 10;
    if (!meng_end(NULL))
        return 11;

    printf("test_c_smoke: ok\n");
    return 0;
}
