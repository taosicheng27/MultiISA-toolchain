/* SPDX-License-Identifier: BSD-3-Clause */
/* emu_common.c - ELF loader, guest memory, permissions and Linux syscalls. */
#include "emu.h"

#include <elf.h>
#include <fcntl.h>

/* ------------------------------------------------------------------ */
/* page permissions                                                    */
/* ------------------------------------------------------------------ */
int emu_map(Cpu *c, uint64_t addr, uint64_t len, int perm) {
    if (!len) return 0;
    if (addr > c->memsz || len > c->memsz - addr) return -1;
    uint64_t first = addr / EMU_PAGE_SIZE;
    uint64_t last = (addr + len - 1) / EMU_PAGE_SIZE;
    if (last >= c->npages) return -1;
    for (uint64_t p = first; p <= last; p++) c->perm[p] |= (unsigned char)perm;
    return 0;
}

int emu_access(Cpu *c, uint64_t addr, uint64_t len, int perm) {
    if (!len) return 0;
    if (addr > c->memsz || len > c->memsz - addr) return -1;
    uint64_t first = addr / EMU_PAGE_SIZE;
    uint64_t last = (addr + len - 1) / EMU_PAGE_SIZE;
    if (last >= c->npages) return -1;
    for (uint64_t p = first; p <= last; p++)
        if ((c->perm[p] & perm) != perm) return -1;
    return 0;
}

static void trap(Cpu *c, int cause, uint64_t value) {
    c->trap_cause = cause;
    c->trap_value = value;
    c->fault = 1;
    c->halted = 1;
}

int mem_read(Cpu *c, uint64_t addr, void *dst, size_t n) {
    if (addr > c->memsz || n > c->memsz - addr || emu_access(c, addr, n, PERM_R)) {
        fprintf(stderr, "[emu] memory fault reading 0x%" PRIx64 " (%zu bytes)\n",
                addr, n);
        if (c->log)
            fprintf(c->log, "[emu] fault read addr=0x%" PRIx64 " len=%zu pc=0x%"
                    PRIx64 " cause=5\n", addr, n, c->pc);
        trap(c, 5, addr);
        return -1;
    }
    memcpy(dst, c->mem + addr, n);
    return 0;
}

int mem_write(Cpu *c, uint64_t addr, const void *src, size_t n) {
    if (addr > c->memsz || n > c->memsz - addr || emu_access(c, addr, n, PERM_W)) {
        fprintf(stderr, "[emu] memory fault writing 0x%" PRIx64 " (%zu bytes)\n",
                addr, n);
        if (c->log)
            fprintf(c->log, "[emu] fault write addr=0x%" PRIx64 " len=%zu pc=0x%"
                    PRIx64 " cause=7\n", addr, n, c->pc);
        trap(c, 7, addr);
        return -1;
    }
    memcpy(c->mem + addr, src, n);
    return 0;
}

uint64_t mem_rd64(Cpu *c, uint64_t addr) {
    uint64_t v = 0;
    if (mem_read(c, addr, &v, 8) != 0) return 0;
    return v;
}
uint32_t mem_rd32(Cpu *c, uint64_t addr) {
    uint32_t v = 0;
    if (mem_read(c, addr, &v, 4) != 0) return 0;
    return v;
}
uint16_t mem_rd16(Cpu *c, uint64_t addr) {
    uint16_t v = 0;
    if (mem_read(c, addr, &v, 2) != 0) return 0;
    return v;
}
uint8_t mem_rd8(Cpu *c, uint64_t addr) {
    uint8_t v = 0;
    if (mem_read(c, addr, &v, 1) != 0) return 0;
    return v;
}
void mem_wr64(Cpu *c, uint64_t addr, uint64_t v) { mem_write(c, addr, &v, 8); }
void mem_wr32(Cpu *c, uint64_t addr, uint32_t v) { mem_write(c, addr, &v, 4); }
void mem_wr16(Cpu *c, uint64_t addr, uint16_t v) { mem_write(c, addr, &v, 2); }
void mem_wr8(Cpu *c, uint64_t addr, uint8_t v) { mem_write(c, addr, &v, 1); }

/* ------------------------------------------------------------------ */
/* file descriptors and syscalls                                       */
/* ------------------------------------------------------------------ */
#define G_O_ACCMODE 3
#define G_O_RDONLY 0
#define G_O_WRONLY 1
#define G_O_RDWR 2
#define G_O_CREAT 0100
#define G_O_EXCL 0200
#define G_O_TRUNC 01000
#define G_O_APPEND 02000
#define G_O_ALLOWED (G_O_ACCMODE | G_O_CREAT | G_O_EXCL | G_O_TRUNC | G_O_APPEND)
#define G_PROT_READ 1
#define G_PROT_WRITE 2
#define G_MAP_PRIVATE 0x02
#define G_MAP_ANONYMOUS 0x20
/* Guest struct stat: 13 little-endian uint64 fields, see sys/stat.h. */
#define GST_FIELDS 13
#define GST_DEV 0
#define GST_INO 1
#define GST_MODE 2
#define GST_NLINK 3
#define GST_UID 4
#define GST_GID 5
#define GST_RDEV 6
#define GST_SIZE 7
#define GST_BLKSIZE 8
#define GST_BLOCKS 9
#define GST_ATIME 10
#define GST_MTIME 11
#define GST_CTIME 12
#define GST_BYTES (GST_FIELDS * 8)

static int fd_alloc(Cpu *c, int hfd) {
    for (int i = 3; i < EMU_MAX_FDS; i++)
        if (c->fd[i] < 0) { c->fd[i] = hfd; return i; }
    return -1;
}

static int guest_str(Cpu *c, uint64_t addr, char *buf, size_t max) {
    for (size_t i = 0; i + 1 < max; i++) {
        uint8_t ch;
        if (mem_read(c, addr + i, &ch, 1) != 0) return -1;
        buf[i] = (char)ch;
        if (!ch) return 0;
    }
    return -1;
}

static int path_component_dotdot(const char *p) {
    while (*p) {
        while (*p == '/') p++;
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0'))
            return 1;
        while (*p && *p != '/') p++;
    }
    return 0;
}

static int resolve_guest_path(Cpu *c, const char *path, char *out, size_t cap) {
    if (!path || !path[0]) return -1;
    if (c->rootfs[0]) {
        if (path[0] == '/' || path_component_dotdot(path)) return -1;
        size_t rlen = strlen(c->rootfs), plen = strlen(path);
        if (rlen + 1 + plen + 1 > cap) return -1;
        memcpy(out, c->rootfs, rlen);
        out[rlen] = '/';
        memcpy(out + rlen + 1, path, plen + 1);
    } else {
        size_t plen = strlen(path);
        if (plen >= cap) return -1;
        memcpy(out, path, plen + 1);
    }
    return 0;
}

static int64_t sys_open_file(Cpu *c, const char *path, int64_t flags,
                             int64_t mode) {
    if (c->fs_none) return -1;
    if (flags < 0 || ((unsigned long)flags & ~(unsigned long)G_O_ALLOWED) != 0)
        return -1;
    int acc = (int)(flags & G_O_ACCMODE);
    if (acc != G_O_RDONLY && acc != G_O_WRONLY && acc != G_O_RDWR)
        return -1;
    if (c->fs_ro && (acc != G_O_RDONLY ||
                     (flags & (G_O_CREAT | G_O_TRUNC | G_O_APPEND)) != 0))
        return -1;
    char host[EMU_PATH_MAX];
    if (resolve_guest_path(c, path, host, sizeof host) != 0) return -1;
    int hflags = acc == G_O_RDONLY ? O_RDONLY :
                 acc == G_O_WRONLY ? O_WRONLY : O_RDWR;
    if (flags & G_O_CREAT) hflags |= O_CREAT;
    if (flags & G_O_EXCL) hflags |= O_EXCL;
    if (flags & G_O_TRUNC) hflags |= O_TRUNC;
    if (flags & G_O_APPEND) hflags |= O_APPEND;
    int hfd = open(host, hflags, (mode_t)(mode & 0777));
    if (hfd < 0) return -1;
    int fd = fd_alloc(c, hfd);
    if (fd < 0) { close(hfd); return -1; }
    if (c->log)
        fprintf(c->log, "[emu] open '%s' (host '%s') flags=%" PRId64
                " -> %d\n", path, host, flags, fd);
    return fd;
}

static uint64_t guest_mode(mode_t m) {
    uint64_t g = 0;
    if (S_ISREG(m)) g = 0100000;
    else if (S_ISDIR(m)) g = 0040000;
    else if (S_ISCHR(m)) g = 0020000;
    else if (S_ISBLK(m)) g = 0060000;
    else if (S_ISFIFO(m)) g = 0010000;
    else if (S_ISLNK(m)) g = 0120000;
    else if (S_ISSOCK(m)) g = 0140000;
    return g | (uint64_t)(m & 07777);
}

static int64_t sys_fstat(Cpu *c, int fd, int64_t buf) {
    struct stat hs;
    uint64_t v[GST_FIELDS];
    if (fd < 0 || fd >= EMU_MAX_FDS || c->fd[fd] < 0) return -1;
    if (buf < 0 || emu_access(c, (uint64_t)buf, GST_BYTES, PERM_W) != 0)
        return -1;
    if (fstat(c->fd[fd], &hs) != 0) return -1;
    memset(v, 0, sizeof v);
    v[GST_DEV] = (uint64_t)hs.st_dev;
    v[GST_INO] = (uint64_t)hs.st_ino;
    v[GST_MODE] = guest_mode(hs.st_mode);
    v[GST_NLINK] = (uint64_t)hs.st_nlink;
    v[GST_UID] = (uint64_t)hs.st_uid;
    v[GST_GID] = (uint64_t)hs.st_gid;
    v[GST_RDEV] = (uint64_t)hs.st_rdev;
    v[GST_SIZE] = (uint64_t)hs.st_size;
    v[GST_BLKSIZE] = (uint64_t)hs.st_blksize;
    v[GST_BLOCKS] = ((uint64_t)hs.st_size + 511ULL) / 512ULL;
    v[GST_ATIME] = (uint64_t)hs.st_atim.tv_sec;
    v[GST_MTIME] = (uint64_t)hs.st_mtim.tv_sec;
    v[GST_CTIME] = (uint64_t)hs.st_ctim.tv_sec;
    memcpy(c->mem + (uint64_t)buf, v, sizeof v);
    if (c->log)
        fprintf(c->log, "[emu] fstat fd=%d size=%" PRIu64 "\n", fd,
                v[GST_SIZE]);
    return 0;
}

static int mmap_find_free(Cpu *c, uint64_t plen, uint64_t *out) {
    for (uint64_t cand = EMU_MMAP_BASE; cand <= EMU_MMAP_END - plen;
         cand += EMU_PAGE_SIZE) {
        int overlap = 0;
        for (int i = 0; i < c->nmmaps; i++) {
            uint64_t a = c->mmaps[i].addr;
            uint64_t e = a + c->mmaps[i].len;
            if (cand < e && a < cand + plen) { overlap = 1; break; }
        }
        if (!overlap) { *out = cand; return 0; }
    }
    return -1;
}

static int64_t sys_mmap(Cpu *c, int64_t a0, int64_t a1, int64_t a2,
                        int64_t a3, int64_t a4, int64_t a5) {
    if (a0 != 0) return -1;
    if (a1 <= 0 || (uint64_t)a1 > EMU_MMAP_SIZE) return -1;
    if ((a2 & ~(int64_t)(G_PROT_READ | G_PROT_WRITE)) != 0 || a2 == 0)
        return -1;
    if (a3 != (G_MAP_PRIVATE | G_MAP_ANONYMOUS)) return -1;
    if (a4 != -1) return -1;
    if (a5 != 0) return -1;
    if (c->nmmaps >= EMU_MAX_MMAPS) return -1;
    uint64_t len = (uint64_t)a1;
    uint64_t plen = (len + EMU_PAGE_SIZE - 1) & ~(EMU_PAGE_SIZE - 1);
    uint64_t addr = 0;
    if (mmap_find_free(c, plen, &addr) != 0) return -1;
    int perm = 0;
    if (a2 & G_PROT_READ) perm |= PERM_R;
    if (a2 & G_PROT_WRITE) perm |= PERM_W;
    if (emu_map(c, addr, plen, perm) != 0) return -1;
    memset(c->mem + addr, 0, (size_t)plen);
    c->mmaps[c->nmmaps].addr = addr;
    c->mmaps[c->nmmaps].len = plen;
    c->nmmaps++;
    if (c->log)
        fprintf(c->log, "[emu] mmap len=%" PRIu64 " -> 0x%" PRIx64
                " prot=%" PRId64 "\n", len, addr, a2);
    return (int64_t)addr;
}

static int64_t sys_munmap(Cpu *c, int64_t a0, int64_t a1) {
    if (a0 <= 0 || a1 <= 0) return -1;
    uint64_t addr = (uint64_t)a0, len = (uint64_t)a1;
    if (len > EMU_MMAP_SIZE) return -1;
    if ((addr & (EMU_PAGE_SIZE - 1)) != 0) return -1;
    if (addr < EMU_MMAP_BASE || addr >= EMU_MMAP_END) return -1;
    uint64_t plen = (len + EMU_PAGE_SIZE - 1) & ~(EMU_PAGE_SIZE - 1);
    if (plen > EMU_MMAP_END - addr) return -1;
    int idx = -1;
    for (int i = 0; i < c->nmmaps; i++) {
        EmuMmap m = c->mmaps[i];
        if (addr >= m.addr && addr + plen <= m.addr + m.len) { idx = i; break; }
    }
    if (idx < 0) return -1;
    EmuMmap old = c->mmaps[idx];
    int has_l = addr > old.addr;
    int has_r = addr + plen < old.addr + old.len;
    if (c->nmmaps - 1 + has_l + has_r > EMU_MAX_MMAPS) return -1;
    for (int j = idx; j + 1 < c->nmmaps; j++) c->mmaps[j] = c->mmaps[j + 1];
    c->nmmaps--;
    if (has_l) {
        c->mmaps[c->nmmaps].addr = old.addr;
        c->mmaps[c->nmmaps].len = addr - old.addr;
        c->nmmaps++;
    }
    if (has_r) {
        c->mmaps[c->nmmaps].addr = addr + plen;
        c->mmaps[c->nmmaps].len = (old.addr + old.len) - (addr + plen);
        c->nmmaps++;
    }
    uint64_t first = addr / EMU_PAGE_SIZE;
    uint64_t last = (addr + plen - 1) / EMU_PAGE_SIZE;
    for (uint64_t p = first; p <= last; p++) c->perm[p] = 0;
    memset(c->mem + addr, 0, (size_t)plen);
    if (c->log)
        fprintf(c->log, "[emu] munmap 0x%" PRIx64 " len=%" PRIu64 "\n",
                addr, len);
    return 0;
}

int64_t emu_syscall(Cpu *c, int64_t num, int64_t a0, int64_t a1, int64_t a2,
                    int64_t a3, int64_t a4, int64_t a5) {
    const Target *t = target_by_emach(c->arch);
    if (!t) return -1;

    if (num == t->sys_write) {
        int fd = (int)a0;
        int hfd = (fd >= 0 && fd < EMU_MAX_FDS) ? c->fd[fd] : -1;
        if (hfd < 0) return -1;
        if (a2 < 0 || a2 > (int64_t)c->memsz) return -1;
        if (emu_access(c, (uint64_t)a1, (uint64_t)a2, PERM_R) != 0) return -1;
        ssize_t n = write(hfd, c->mem + a1, (size_t)a2);
        if (c->log)
            fprintf(c->log, "[emu] write fd=%d addr=0x%" PRIx64 " len=%" PRId64
                    " -> %zd\n", fd, (uint64_t)a1, a2, n);
        return n < 0 ? -1 : (int64_t)n;
    }
    if (num == t->sys_read) {
        int fd = (int)a0;
        int hfd = (fd >= 0 && fd < EMU_MAX_FDS) ? c->fd[fd] : -1;
        if (hfd < 0) return -1;
        if (a2 < 0 || a2 > (1 << 20)) return -1;
        if (emu_access(c, (uint64_t)a1, (uint64_t)a2, PERM_W) != 0) return -1;
        ssize_t n = read(hfd, c->mem + a1, (size_t)a2);
        if (c->log)
            fprintf(c->log, "[emu] read fd=%d addr=0x%" PRIx64 " len=%" PRId64
                    " -> %zd\n", fd, (uint64_t)a1, a2, n);
        return n < 0 ? -1 : (int64_t)n;
    }
    if (num == t->sys_open) {
        int64_t dirfd = t->open_at ? a0 : -100;
        int64_t pathp = t->open_at ? a1 : a0;
        int64_t flags = t->open_at ? a2 : a1;
        int64_t mode = t->open_at ? a3 : a2;
        if (t->open_at && dirfd != -100) return -1;
        char path[EMU_PATH_MAX];
        if (guest_str(c, (uint64_t)pathp, path, sizeof path) != 0) return -1;
        return sys_open_file(c, path, flags, mode);
    }
    if (num == t->sys_close) {
        int fd = (int)a0;
        if (fd < 0) return -1;
        if (fd < 3) return 0;
        if (fd >= EMU_MAX_FDS || c->fd[fd] < 0) return -1;
        int rc = close(c->fd[fd]);
        c->fd[fd] = -1;
        return rc < 0 ? -1 : 0;
    }
    if (num == t->sys_lseek) {
        int fd = (int)a0;
        if (fd < 0 || fd >= EMU_MAX_FDS || c->fd[fd] < 0) return -1;
        int wh = (int)a2;
        if (wh < 0 || wh > 2) return -1;
        off_t r = lseek(c->fd[fd], (off_t)a1, wh);
        return r < 0 ? -1 : (int64_t)r;
    }
    if (num == t->sys_mmap)
        return sys_mmap(c, a0, a1, a2, a3, a4, a5);
    if (num == t->sys_munmap)
        return sys_munmap(c, a0, a1);
    if (num == t->sys_fstat)
        return sys_fstat(c, (int)a0, a1);
    if (num == t->sys_brk) {
        uint64_t want = (uint64_t)a0;
        if (!want) return (int64_t)c->brk_cur;
        if (want < c->brk_base || want > c->heap_limit || want < c->brk_cur)
            return (int64_t)c->brk_cur;
        if (emu_map(c, c->brk_cur, want - c->brk_cur, PERM_R | PERM_W) != 0)
            return (int64_t)c->brk_cur;
        if (c->log)
            fprintf(c->log, "[emu] brk 0x%" PRIx64 " -> 0x%" PRIx64 "\n",
                    c->brk_cur, want);
        c->brk_cur = want;
        return (int64_t)c->brk_cur;
    }
    if (num == t->sys_getpid) return 1;
    if (num == t->sys_exit) {
        c->exit_code = (int)(a0 & 0xff);
        c->halted = 1;
        if (c->log) fprintf(c->log, "[emu] exit(%d)\n", c->exit_code);
        return 0;
    }
    fprintf(stderr, "[emu] unsupported syscall %" PRId64 "\n", num);
    if (c->log) fprintf(c->log, "[emu] unsupported syscall %" PRId64 "\n", num);
    c->trap_cause = 8; /* environment call */
    c->trap_value = (uint64_t)num;
    c->halted = 1;
    c->exit_code = 127;
    return -1;
}

/* ------------------------------------------------------------------ */
/* initial stack: [argc][argv...][NULL][envp...][NULL]                 */
/* ------------------------------------------------------------------ */
static int push_bytes(Cpu *c, uint64_t *sp, const void *p, size_t n) {
    if (*sp < n || *sp - n < c->stack_bottom) return -1;
    *sp -= n;
    memcpy(c->mem + *sp, p, n);
    return 0;
}

static uint64_t build_initial_stack(Cpu *c, int argc, char **argv) {
    static const char *env[] = {"MYOS=1", NULL};
    uint64_t sp = EMU_STACK_TOP - EMU_STACK_SLACK;
    uint64_t argp[64];
    uint64_t envp[8];
    int na = argc > 64 ? 64 : argc;
    if (na < 1) na = 1;
    for (int i = na - 1; i >= 0; i--) {
        const char *s = (i < argc && argv && argv[i]) ? argv[i] : "program";
        size_t n = strlen(s) + 1;
        if (push_bytes(c, &sp, s, n) != 0) return 0;
        argp[i] = sp;
    }
    int ne = 0;
    while (env[ne]) ne++;
    for (int i = ne - 1; i >= 0; i--) {
        size_t n = strlen(env[i]) + 1;
        if (push_bytes(c, &sp, env[i], n) != 0) return 0;
        envp[i] = sp;
    }
    sp &= ~15ULL;
    uint64_t zero = 0;
    if (push_bytes(c, &sp, &zero, 8) != 0) return 0; /* env terminator */
    for (int i = ne - 1; i >= 0; i--)
        if (push_bytes(c, &sp, &envp[i], 8) != 0) return 0;
    if (push_bytes(c, &sp, &zero, 8) != 0) return 0; /* argv terminator */
    for (int i = na - 1; i >= 0; i--)
        if (push_bytes(c, &sp, &argp[i], 8) != 0) return 0;
    uint64_t av = (uint64_t)na;
    if (push_bytes(c, &sp, &av, 8) != 0) return 0;
    return sp;
}

int emu_load_elf(const char *path, const Target *t, int argc, char **argv,
                 const EmuConfig *cfg, Cpu **out) {
    char rootbuf[EMU_PATH_MAX];
    int have_root = 0;
    if (cfg && cfg->rootfs && cfg->rootfs[0]) {
        if (!realpath(cfg->rootfs, rootbuf)) {
            fprintf(stderr, "[emu] invalid --rootfs directory: %s\n",
                    cfg->rootfs);
            return -1;
        }
        have_root = 1;
    }
    size_t len = 0;
    unsigned char *data = (unsigned char *)read_file(path, &len);
    if (!data) {
        fprintf(stderr, "[emu] cannot read %s\n", path);
        return -1;
    }
    if (len < sizeof(Elf64_Ehdr) || memcmp(data, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "[emu] %s is not an ELF file\n", path);
        free(data);
        return -1;
    }
    Elf64_Ehdr eh;
    memcpy(&eh, data, sizeof eh);
    if (eh.e_type != ET_EXEC) {
        fprintf(stderr, "[emu] %s is not an executable\n", path);
        free(data);
        return -1;
    }
    if (eh.e_machine != (Elf64_Half)t->emach) {
        fprintf(stderr, "[emu] machine mismatch: file %u, emulator %u\n",
                (unsigned)eh.e_machine, (unsigned)t->emach);
        free(data);
        return -1;
    }
    if (eh.e_phentsize != sizeof(Elf64_Phdr) || eh.e_phoff > len ||
        (uint64_t)eh.e_phnum * sizeof(Elf64_Phdr) > len - eh.e_phoff) {
        fprintf(stderr, "[emu] truncated or unsupported program headers\n");
        free(data);
        return -1;
    }
    Cpu *c = (Cpu *)xcalloc(1, sizeof *c);
    c->mem = (unsigned char *)xcalloc(1, EMU_MEM_SIZE);
    c->memsz = EMU_MEM_SIZE;
    c->npages = EMU_MEM_SIZE / EMU_PAGE_SIZE;
    c->perm = (unsigned char *)xcalloc((size_t)c->npages, 1);
    c->arch = t->emach;
    c->pc = eh.e_entry;
    c->log = g_log;
    for (int i = 0; i < EMU_MAX_FDS; i++) c->fd[i] = -1;
    c->fd[0] = 0;
    c->fd[1] = 1;
    c->fd[2] = 2;
    if (have_root) {
        if (strlen(rootbuf) >= sizeof c->rootfs) {
            fprintf(stderr, "[emu] --rootfs path is too long\n");
            free(data);
            free(c->perm);
            free(c->mem);
            free(c);
            return -1;
        }
        memcpy(c->rootfs, rootbuf, strlen(rootbuf) + 1);
    }
    c->fs_ro = cfg ? cfg->fs_ro : 0;
    c->fs_none = cfg ? cfg->fs_none : 0;

    const unsigned char *phbase = data + eh.e_phoff;
    uint64_t maxend = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        Elf64_Phdr p;
        memcpy(&p, phbase + (size_t)i * sizeof p, sizeof p);
        if (p.p_type != PT_LOAD) continue;
        if (p.p_vaddr > c->memsz || p.p_memsz > c->memsz - p.p_vaddr ||
            p.p_offset > len || p.p_filesz > len - p.p_offset ||
            p.p_filesz > p.p_memsz) {
            fprintf(stderr, "[emu] segment %d does not fit in guest memory\n", i);
            free(data);
            free(c->perm);
            free(c->mem);
            free(c);
            return -1;
        }
        int pm = 0;
        if (p.p_flags & PF_R) pm |= PERM_R;
        if (p.p_flags & PF_W) pm |= PERM_W;
        if (p.p_flags & PF_X) { pm |= PERM_X | PERM_R; }
        emu_map(c, p.p_vaddr, p.p_memsz, pm);
        if (p.p_filesz)
            memcpy(c->mem + p.p_vaddr, data + p.p_offset, (size_t)p.p_filesz);
        if (p.p_memsz > p.p_filesz)
            memset(c->mem + p.p_vaddr + p.p_filesz, 0,
                   (size_t)(p.p_memsz - p.p_filesz));
        uint64_t end = p.p_vaddr + p.p_memsz;
        if (end > maxend) maxend = end;
        if (g_log)
            fprintf(g_log, "[emu] PT_LOAD vaddr=0x%" PRIx64 " filesz=%" PRIu64
                    " memsz=%" PRIu64 " flags=%u perm=%d\n", p.p_vaddr,
                    p.p_filesz, p.p_memsz, p.p_flags, pm);
    }
    /* stack: 1 MiB RW below an unmapped guard page at the top */
    c->stack_bottom = EMU_STACK_TOP - EMU_STACK_SIZE;
    emu_map(c, c->stack_bottom, EMU_STACK_SIZE, PERM_R | PERM_W);
    if (maxend >= c->stack_bottom || maxend > EMU_MMAP_BASE) {
        fprintf(stderr, "[emu] image overlaps the stack or mmap region\n");
        free(data);
        free(c->perm);
        free(c->mem);
        free(c);
        return -1;
    }
    /* heap grows upward from the image, stopping below the mmap window */
    c->brk_base = align_up(maxend ? maxend : EMU_PAGE_SIZE, EMU_PAGE_SIZE);
    c->brk_cur = c->brk_base;
    c->heap_limit = EMU_MMAP_BASE - EMU_HEAP_GAP;
    if (c->brk_base > c->heap_limit) {
        fprintf(stderr, "[emu] image leaves no room for the heap region\n");
        free(data);
        free(c->perm);
        free(c->mem);
        free(c);
        return -1;
    }
    uint64_t sp = build_initial_stack(c, argc, argv);
    if (!sp) {
        fprintf(stderr, "[emu] initial stack does not fit in the stack region\n");
        free(data);
        free(c->perm);
        free(c->mem);
        free(c);
        return -1;
    }
    c->stack_top = sp;
    switch (t->id) {
    case ARCH_X86_64: c->x[4] = sp; break;       /* rsp */
    case ARCH_AARCH64: c->x[31] = sp; break;     /* sp */
    case ARCH_RISCV64: c->x[2] = sp; break;      /* sp */
    case ARCH_LINXISA: c->x[1] = sp; break;      /* R1 = sp */
    case ARCH_LOONGARCH64: c->x[3] = sp; break;  /* sp */
    default: break;
    }
    if (g_log)
        fprintf(g_log, "[emu] entry=0x%" PRIx64 " sp=0x%" PRIx64 " image_end=0x%"
                PRIx64 " stack=[0x%" PRIx64 ",0x%" PRIx64 ")\n", c->pc, sp,
                maxend, c->stack_bottom, (uint64_t)EMU_STACK_TOP);
    free(data);
    *out = c;
    return 0;
}

int emu_run(const char *path, const Target *t, int argc, char **argv,
            const EmuConfig *cfg) {
    Cpu *c = NULL;
    if (emu_load_elf(path, t, argc, argv, cfg, &c) != 0) return 126;
    if (g_log) {
        fprintf(g_log, "===== begin execution %s (%s) =====\n", path, t->name);
        fflush(g_log);
    }
    int rc = t->run(c);
    if (rc != 0 && !c->fault)
        fprintf(stderr, "[emu] execution failed at pc=0x%" PRIx64 "\n", c->pc);
    if (c->fault)
        fprintf(stderr, "[emu] trap cause=%d value=0x%" PRIx64 " pc=0x%" PRIx64
                "\n", c->trap_cause, c->trap_value, c->pc);
    if (g_log) {
        fprintf(g_log, "===== end execution steps=%lld exit=%d fault=%d cause=%d "
                "tval=0x%" PRIx64 " =====\n", c->steps, c->exit_code, c->fault,
                c->trap_cause, c->trap_value);
        fflush(g_log);
    }
    int code = c->fault ? 125 : c->exit_code;
    if (rc != 0 && code == 0) code = 126;
    for (int i = 3; i < EMU_MAX_FDS; i++)
        if (c->fd[i] >= 0) close(c->fd[i]);
    free(c->perm);
    free(c->mem);
    free(c);
    return code;
}
