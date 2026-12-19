/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * myrelf.x.03.c - 可变参数宏与 my_printf/vprintf、envp 验证。
 */

#ifndef STEPX
#define STEPX 3
#endif
//==================================================
#include <stdio.h>
#include <stdarg.h>

int my_printf(const char *format, ... )
{
    va_list args;
    va_start(args, format);
    int iret = vprintf(format, args);
    va_end(args);

    return iret;
}

//增加变长参数函数;
#define xlog_info(...) do{my_printf(__VA_ARGS__);}while(0)
//#define xlog_info(...)  do{printf(__VA_ARGS__);}while(0)

int parse_args(int argc, const char* const argv[])
{
    xlog_info("  >> func:%s(%d, %p) entry. ==> >>\n", __func__, argc, argv);
    for(int i=0; i<argc; i++)
    {
        xlog_info("   ==> (%p)argv[%02d] = {\"%s\"};\n", argv[i], i, argv[i]);
    }

    xlog_info("  >> func:%s() quit. <== <<\n", __func__);

    return 0;
}

int parse_envs(const char* const * const penv)
{
    xlog_info("  >> func:%s(%p) entry. ==> >>\n", __func__, penv);
    for(int i=0; penv[i]!=NULL && i<5; i++)
    //for(int i=0; penv[i]!=NULL; i++)
    {
        xlog_info("   ==> (%p)penv[%02d] = {\"%s\"};\n", *(penv+i), i, penv[i]);
    }

    xlog_info("  >> func:%s() quit. <== <<\n", __func__);

    return 0;
}

int main(int argc, const char* const argv[], const char* const * const penv)
{
    xlog_info("  >> the app starting ... ...\n\n");

    int iret = 0;
    do{
        iret = parse_envs(penv);
        iret = parse_args(argc, argv);
        xlog_info("\n");

    }while(0);

    xlog_info("\n");
    xlog_info("  >> the app exit.(err=%d;ver=x.03)\n\n", iret);

    return 0;
}
