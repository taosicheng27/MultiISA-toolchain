/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * myrelf.x.00.c - 最小输出与启动/退出路径验证（由 scripts/myrelf-test.sh 执行）。
 */

#ifndef STEPX
#define STEPX 0
#endif
//==================================================

#include <stdio.h>


int main(int argc, char *argv[])
{
    printf("  >> the app starting ... ...\n");
    printf("  >> the app exit.\n");

    return 0;
}
