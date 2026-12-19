/* SPDX-License-Identifier: BSD-3-Clause */
/* exitdtor.c - exit() must run the .fini chain before terminating. */
#include <stdio.h>
#include <stdlib.h>

__attribute__((destructor))
void on_exit(void) {
    puts("exit: dtor");
}

int main(void) {
    puts("main: calling exit");
    exit(7);
    puts("main: unreachable");
    return 0;
}
