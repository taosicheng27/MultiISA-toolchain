/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * myrelf.x.02.c - 三参数 main(argc, argv, envp) 与环境变量遍历验证。
 */

#ifndef STEPX
#define STEPX 2
#endif
//==================================================
#include <stdio.h>

int parse_args(int argc, const char *const argv[])
{
    printf("  >> func:%s(%d, %p) entry. ==> >>\n", __func__, argc, argv);
    for (int i = 0; i < argc; i++)
    {
        printf("   ==> (%p)argv[%02d] = {\"%s\"};\n", argv[i], i, argv[i]);
    }

    printf("  >> func:%s() quit. <== <<\n", __func__);

    return 0;
}

int parse_envs(const char *const *const penv)
{
    printf("  >> func:%s(%p) entry. ==> >>\n", __func__, penv);
    for (int i = 0; penv[i] != NULL; i++)
    {
        printf("   ==> (%p)penv[%02d] = {\"%s\"};\n", *(penv + i), i, penv[i]);
    }

    printf("  >> func:%s() quit. <== <<\n", __func__);

    return 0;
}

int main(int argc, const char *const argv[], const char *const *const penv)
{
    printf("  >> the app starting ... ...\n\n");

    int iret = 0;
    do
    {
        iret = parse_args(argc, argv);

        printf("\n");
        iret = parse_envs(penv);
    } while (0);

    printf("\n");
    printf("  >> the app exit.(err=%d;ver=x.%02d)\n\n", iret, STEPX);

    return 0;
}
