/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * emu.h - shared ELF loader, guest memory and syscall support for the
 * five instruction-set simulators.
 */
#ifndef EMU_H
#define EMU_H

#include "target.h"

#define EMU_MEM_SIZE (64ULL * 1024 * 1024)
#define EMU_PAGE_SIZE 4096ULL
#define EMU_STACK_GUARD 4096ULL
#define EMU_STACK_SIZE (1024ULL * 1024)
/* The top page is an unmapped guard page; the stack grows down below it. */
#define EMU_STACK_TOP (EMU_MEM_SIZE - EMU_STACK_GUARD)
/* Keep a mapped gap below the guard so small over-reads of the initial
 * argv/env area (e.g. hexdump-style programs) stay inside the stack. */
#define EMU_STACK_SLACK 4096ULL

/* Reserved mmap window (4 MiB) below the stack, and heap ceiling below it. */
#define EMU_MMAP_SIZE (4ULL * 1024 * 1024)
#define EMU_MMAP_GAP  (64ULL * 1024)
#define EMU_MMAP_END  (EMU_STACK_TOP - EMU_STACK_SIZE - EMU_MMAP_GAP)
#define EMU_MMAP_BASE (EMU_MMAP_END - EMU_MMAP_SIZE)
#define EMU_HEAP_GAP  (64ULL * 1024)

typedef struct EmuConfig {
    const char *rootfs;  /* NULL/empty: keep host paths; else chroot-like dir */
    int fs_ro;           /* reject write/create/truncate/append opens */
    int fs_none;         /* reject all file opens */
} EmuConfig;

/* Load an executable into a freshly allocated Cpu. Returns 0 on success.
 * argc/argv are exposed to the guest on its initial stack. */
int emu_load_elf(const char *path, const Target *t, int argc, char **argv,
                 const EmuConfig *cfg, Cpu **out);

/* Guest memory access with bounds checking. Return 0 on success. */
int mem_read(Cpu *c, uint64_t addr, void *dst, size_t n);
int mem_write(Cpu *c, uint64_t addr, const void *src, size_t n);
uint64_t mem_rd64(Cpu *c, uint64_t addr);
uint32_t mem_rd32(Cpu *c, uint64_t addr);
uint16_t mem_rd16(Cpu *c, uint64_t addr);
uint8_t mem_rd8(Cpu *c, uint64_t addr);
void mem_wr64(Cpu *c, uint64_t addr, uint64_t v);
void mem_wr32(Cpu *c, uint64_t addr, uint32_t v);
void mem_wr16(Cpu *c, uint64_t addr, uint16_t v);
void mem_wr8(Cpu *c, uint64_t addr, uint8_t v);

/* Linux-style syscalls: write/exit/read/open/close/lseek/brk/getpid,
 * plus anonymous mmap/munmap and fstat. */
int64_t emu_syscall(Cpu *c, int64_t num, int64_t a0, int64_t a1, int64_t a2,
                    int64_t a3, int64_t a4, int64_t a5);

int emu_run(const char *path, const Target *t, int argc, char **argv,
            const EmuConfig *cfg);

/* Map/unmap guest pages for the heap and check access rights. */
int emu_map(Cpu *c, uint64_t addr, uint64_t len, int perm);
int emu_access(Cpu *c, uint64_t addr, uint64_t len, int perm);

/* Helpers for sign extension used by decoders. */
static inline int64_t sext(uint64_t v, int bits) {
    uint64_t m = 1ULL << (bits - 1);
    return (int64_t)((v ^ m) - m);
}
static inline int64_t sext32(uint32_t v) { return (int64_t)(int32_t)v; }

#endif /* EMU_H */
