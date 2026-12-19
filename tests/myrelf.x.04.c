/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * myrelf.x.04.c - 块作用域、字符串转义、扩展 ctype 与 hexdump 验证。
 */

#ifndef STEPX
#define STEPX 4
#endif
//==================================================
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <assert.h>
#include <ctype.h>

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


void xhexdump0(const void* const pData, int iNum)
{
    xlog_info("    =>> func:%s(%p, %d) is called. @line(%d)\n", __func__, pData, iNum, __LINE__);
    const int8_t* const pHexData = pData;
    assert(pHexData != NULL);

    printf("        //00000000  7f 45 4c 46 02 01 01 00  00 00 00 00 00 00 00 00  |.ELF............|\n");
    printf("        //00000010  03 00 3e 00 01 00 00 00  80 10 00 00 00 00 00 00  |..>.............|\n");
    printf("        //00000020  40 00 00 00 00 00 00 00  d0 3e 00 00 00 00 00 00  |................|\n");
    printf("        //00000030  00 00 00 00 40 00 38 00  0d 00 40 00 25 00 24 00  |................|\n");
    printf("        //00000040  06 00 00 00 04 00 00 00  40 00 00 00 00 00 00 00  |................|\n");
    printf("        //00000050  40 00 00 00 00 00 00 00  40 00 00 00 00 00 00 00  |................|\n");
    printf("        //00000060  d8 02 00 00 00 00 00 00  d8 02 00 00 00 00 00 00  |................|\n");
    printf("        //00000070  08 00 00 00 00 00 00 00  03 00 00 00 04 00 00 00  |................|\n");
    printf("        //00000080  18 03 00 00 00 00 00 00  18 03 00 00 00 00 00 00  |................|\n");
    printf("        //00000090  18 03 00 00 00 00 00 00  1c 00 00 00 00 00 00 00  |................|\n");
    printf("        //000000a0  1c 00 00 00 00 00 00 00  01 00 00 00 00 00 00 00  |................|\n");
    printf("        //000000b0  01 00 00 00 04 00 00 00  00 00 00 00 00 00 00 00  |................|\n");
    printf("        //000000c0  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|\n");
    printf("        //000000d0  88 06 00 00 00 00 00 00  88 06 00 00 00 00 00 00  |................|\n");
    printf("        //000000e0  00 10 00 00 00 00 00 00  01 00 00 00 05 00 00 00  |................|\n");

    return ;
}

void xhexdump1(const void* const pData, int iNum)
{
    xlog_info("    =>> func:%s(%p, %d) is called. @line(%d)\n", __func__, pData, iNum, __LINE__);
    const int8_t* const pHexData = pData;
    assert(pHexData != NULL);
    assert(iNum>0 && iNum<16*1000);

    int iCow = (iNum%16==0) ? (iNum/16) : (iNum/16+1);

    for(int i=0; i<iCow; i++)
    {
        printf("        //00000000  7f 45 4c 46 02 01 01 00  00 00 00 00 00 00 00 00  |.ELF............|\n");
    }

    return ;
}

void xhexdump2(const void* const pData, int iNum)
{
    xlog_info("    =>> func:%s(%p, %d) is called. @line(%d)\n", __func__, pData, iNum, __LINE__);
    const uint8_t* const pHexData = pData;
    assert(pHexData != NULL);
    assert(iNum>0 && iNum<16*1000);

    int iCow = (iNum%16==0) ? (iNum/16) : (iNum/16+1);

    for(int i=0; i<iCow; i++)
    {
        printf("        //00000000|");
        printf("7f 45 4c 46 02 01 01 00 ");
        printf(" 00 00 00 00 00 00 00 00");
        printf("|.ELF............|");
        printf("\n");
    }

    return ;
}

void xhexdump(const void* const pData, int iNum)
{
    xlog_info("    =>> func:%s(%p, %d) is called. @line(%d)\n", __func__, pData, iNum, __LINE__);
    const uint8_t* const pHexData = pData;
    assert(pHexData != NULL);
    assert(iNum>=0 && iNum<16*1000);
    xlog_info("    =================================================================================\n");
    xlog_info("    0x%012x", pHexData);
    xlog_info(                  "|00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f|0123456789abcdef|\n");
    xlog_info("        -----------------------------------------------------------------------------\n");

    int iCow = (iNum%16==0) ? (iNum/16) : (iNum/16+1);
    for(int i=0; i<iCow; i++)
    {
        xlog_info("        //%08x|", i*16);

        xlog_info("\e[32m");
        for(int j=0; j<8; j++)
        {
            if((i*16+j)<iNum)
                xlog_info("%02x ", pHexData[i*16+j]);
            else
                xlog_info("   ");
        }

        for(int j=8; j<16; j++)
        {
            if((i*16+j)<iNum)
                xlog_info(" %02x", pHexData[i*16+j]);
            else
                xlog_info("   ");
        }
        xlog_info("\e[0m");

        xlog_info("|");
        for(int j=0; j<16; j++)
        {
            if((i*16+j)<iNum)
            {
                uint8_t show_c =  pHexData[i*16+j];
                do{
                    if(isalpha(show_c)) break;
                    if(isdigit(show_c)) break;
                    if(ispunct(show_c)) break;
                    if(show_c == 0x20 ) break;
                    if(show_c == 0x0  ) break;
                    show_c = '.';
                }while(0);

                if(show_c == 0x0)
                    xlog_info("\e[31m.\e[0m");
                else
                    xlog_info("%c", show_c);
            }
            else
            {
                xlog_info(" ");
            }
        }
        xlog_info("|\n");
    }
    xlog_info("        =============================================================================\n");
    xlog_info("\n");
    return ;
}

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
    {
        xlog_info("   ==> (%p)penv[%02d] = {\"%s\"};\n", *(penv+i), i, penv[i]);
    }

    xlog_info("  >> func:%s() quit. <== <<\n", __func__);

    return 0;
}

int main(int argc, const char* const argv[], const char* const * const penv)
{
    xlog_info("  >> the app starting ... ...\n\n");
    xhexdump0(argv, 16*10);
    xlog_info("\n");
    xhexdump1(argv, 16*10);
    xlog_info("\n");
    xhexdump2(argv, 16*10);
    xlog_info("\n");

    xhexdump(argv, 16*10+1);
    xhexdump(argv, 16*10+15);
    xhexdump(argv, 0);
    xhexdump(argv, 1);
    xhexdump(argv, 8);
    xhexdump(argv, 9);
    xhexdump(argv, 15);
    xhexdump(argv, 16);
    xhexdump(argv, 16*2+1);
    xhexdump(argv, 16*2+15);

    int iret = 0;
    do{
        //iret = parse_envs(penv);
        //iret = parse_args(argc, argv);
        //xlog_info("\n");

    }while(0);
    xlog_info("\n");
    xlog_info("  >> the app exit.(err=%d;ver=x.04)\n\n", iret);

    return 0;
}
