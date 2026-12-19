/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * obj.h - a small ELF64 relocatable-object layer.
 *
 * The assembler emits ordinary ET_REL ELF files with six allocatable
 * sections and three private relocation types:
 *
 *   R_MY_ABS    = 32  : patch an absolute address into an instruction
 *                       sequence (the sequence length is encoded in the
 *                       addend field? no - it is implied by the arch).
 *   R_MY_ABS64  = 33  : patch a raw 64-bit little-endian data word.
 *   R_MY_BRANCH = 34  : patch a pc-relative branch/call displacement.
 *
 * Keeping relocation processing private lets one linker serve five very
 * different instruction encodings while still producing standard ELF
 * executables that objdump/readelf can inspect.
 */
#ifndef OBJ_H
#define OBJ_H

#include "mytool.h"

#define MY_EM_LINXISA 0x4C58 /* no official EM_* value; "LX" */

enum {
    SEC_TEXT = 0,
    SEC_RODATA = 1,
    SEC_DATA = 2,
    SEC_BSS = 3,
    SEC_INIT = 4,   /* .init: startup prologue + constructor calls */
    SEC_FINI = 5,   /* .fini: destructor calls + startup epilogue */
    SEC_COUNT = 6
};

enum {
    FIX_ABS_INSN = 32, /* absolute address into an instruction sequence */
    FIX_ABS64 = 33,    /* absolute address into a data word          */
    FIX_BRANCH = 34    /* pc-relative branch/call                    */
};

typedef struct {
    char name[128];
    int sec;      /* SEC_* or -1 for undefined */
    uint64_t off; /* offset within section */
    uint64_t size;
    int global;
    int is_func;
} ObjSym;

typedef struct {
    int sec;      /* section containing the fixup */
    uint32_t off; /* byte offset in that section */
    int type;     /* FIX_* */
    int size;     /* bytes occupied by the patched sequence */
    char sym[128];
    int64_t addend;
} Fixup;

typedef struct {
    int emach;
    Buf sec[SEC_COUNT];
    uint64_t bss_size;
    ObjSym *syms;
    int nsyms, capsyms;
    Fixup *fix;
    int nfix, capfix;
} Obj;

void obj_init(Obj *o, int emach);
void obj_free(Obj *o);
ObjSym *obj_add_sym(Obj *o, const char *name, int sec, uint64_t off, int global,
                    int is_func);
ObjSym *obj_find_sym(Obj *o, const char *name);
void obj_add_fix(Obj *o, int sec, uint32_t off, int type, const char *sym,
                 int64_t addend, int size);
const char *sec_name(int sec);

/* ELF relocatable writer/reader. Return 0 on success. */
int obj_write_elf(const Obj *o, const char *path);
int obj_read_elf(const char *path, Obj *o);
int obj_read_elf_mem(const unsigned char *data, size_t len, Obj *o);

/* Simple ar archive support (all members are ELF relocatable objects). */
int ar_write(const char *path, char **files, int nfiles);
int ar_read(const char *path, Obj **objs, int *count);
/* Also returns the member name for each parsed object (caller frees). */
int ar_read_named(const char *path, Obj **objs, char ***names, int *count);
int ar_list(const char *path, int verbose);
/* Extract every member into directory dir ("" or NULL = current dir). */
int ar_extract(const char *path, const char *dir);

#endif /* OBJ_H */
