/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * target.h - architecture back-end interface.
 *
 * One Target describes everything the assembler, linker, disassembler
 * and emulator need to know about an instruction set.  The code
 * generator uses the target name to pick its per-architecture emitter.
 */
#ifndef TARGET_H
#define TARGET_H

#include "obj.h"

enum {
    ARCH_X86_64 = 0,
    ARCH_AARCH64,
    ARCH_RISCV64,
    ARCH_LOONGARCH64,
    ARCH_LINXISA,
    ARCH_COUNT
};

/* Emulated CPU state.  Registers are stored in hardware encoding order.
 * x86-64 uses x[0..15] for rax..r15 and pc/flags are separate.
 * AArch64 uses x[0..30], x[31] is xzr/sp depending on context.
 * RISC-V/LinxISA/LoongArch use x[0..31] in encoding order.
 */
#define EMU_MAX_FDS 32
#define EMU_MAX_MMAPS 32
#define EMU_PATH_MAX 4096

typedef struct EmuMmap {
    uint64_t addr;
    uint64_t len;
} EmuMmap;

typedef struct Cpu {
    unsigned char *mem;
    uint64_t memsz;
    uint64_t x[32];
    uint64_t pc;
    uint64_t flags; /* x86: CF/PF/AF/ZF/SF/OF bits */
    uint64_t stack_top;
    uint64_t stack_bottom;   /* lowest mapped stack page */
    uint64_t csr[4096];      /* RISC-V/LinxISA CSR file (12-bit address) */
    uint64_t reservation;    /* LR/SC reservation address */
    int has_reservation;
    /* one permission byte per 4 KiB page: PERM_R | PERM_W | PERM_X */
    unsigned char *perm;
    uint64_t npages;
    /* program break (brk) */
    uint64_t brk_base, brk_cur, heap_limit;
    /* host file descriptors 0..31 (-1 = closed; 0/1/2 are stdio) */
    int fd[EMU_MAX_FDS];
    /* anonymous mmap regions in the reserved mmap window */
    EmuMmap mmaps[EMU_MAX_MMAPS];
    int nmmaps;
    /* filesystem isolation options */
    char rootfs[EMU_PATH_MAX];
    int fs_ro;
    int fs_none;
    int trap_cause;          /* last trap cause (RISC-V MCAUSE-style) */
    uint64_t trap_value;     /* faulting address / instruction */
    int halted;
    int exit_code;
    int fault;
    long long steps;
    int arch;
    FILE *log;
} Cpu;

#define PERM_R 1
#define PERM_W 2
#define PERM_X 4

typedef struct AsmCtx {
    Obj *obj;
    int sec;      /* current section */
    int line;     /* source line for diagnostics */
    const char *file;
} AsmCtx;

typedef int (*EncodeFn)(AsmCtx *c, const char *mn, char ops[][128], int nops);

typedef struct Target {
    int id;
    const char *name;   /* x86_64 */
    const char *triple; /* x86_64-linux-myos */
    int emach;          /* ELF e_machine */
    uint64_t load_base; /* preferred image base for executables */
    int sys_read;       /* Linux syscall numbers used by the runtime */
    int sys_write;
    int sys_open;       /* plain open, or openat with open_at = 1 */
    int sys_close;
    int sys_lseek;
    int sys_brk;
    int sys_getpid;
    int sys_mmap;
    int sys_munmap;
    int sys_fstat;
    int open_at;        /* sys_open takes (dirfd, path, flags) */
    int sys_exit;
    int local_base;     /* first local slot offset from fp (positive) */
    EncodeFn encode;
    /* Patch an absolute address into an instruction sequence. */
    void (*patch_abs)(unsigned char *p, int size, int64_t value);
    /* Patch a pc-relative displacement. S = symbol address, P = insn addr.
     * Returns 1 on success, 0 if the displacement does not fit the field. */
    int (*patch_branch)(unsigned char *p, int size, int64_t S, int64_t P);
    /* Execute until halted. Returns 0 on normal exit. */
    int (*run)(Cpu *c);
    /* Disassemble one instruction, return bytes consumed (0 = unknown). */
    int (*disasm)(const unsigned char *p, int len, char *out, size_t outsz);
} Target;

extern const Target tgt_x86_64;
extern const Target tgt_aarch64;
extern const Target tgt_riscv64;
extern const Target tgt_loongarch64;
extern const Target tgt_linxisa;

const Target *target_by_name(const char *name);
const Target *target_by_emach(int emach);
/* Match "<triple>-<suffix>" or a bare "<suffix>"; returns NULL if none. */
const Target *target_from_argv0(const char *argv0, const char *suffix);
const char *arch_name(int id);

/* Assembler helpers used by target encoders. */
void asm_emit(AsmCtx *c, const void *p, size_t n);
void asm_emit_u32(AsmCtx *c, uint32_t v);
void asm_emit_u64(AsmCtx *c, uint64_t v);
uint64_t asm_offset(AsmCtx *c);
void asm_fix(AsmCtx *c, int type, const char *sym, int64_t addend, int size);

#endif /* TARGET_H */
