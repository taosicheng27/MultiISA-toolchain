/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * main.c - mycc, the GCC-like compiler driver.
 *
 * Examples:
 *   mycc --target=riscv64 -S demo.c
 *   mycc --target=riscv64 -c -o demo.o demo.c
 *   mycc --target=riscv64 -o demo demo.o
 *   mycc --target=riscv64 -o demo demo.c
 *
 * In link mode the driver prepends the per-architecture crt objects and
 * appends libmyc; objects and archives given on the command line are
 * passed straight to myld.
 */
#include "cc.h"

#include <sys/wait.h>

static int run_tool(char *const argv[], int verbose) {
    Buf cmd;
    buf_init(&cmd);
    for (int i = 0; argv[i]; i++) {
        if (i) buf_putc(&cmd, ' ');
        buf_puts(&cmd, argv[i]);
    }
    buf_putc(&cmd, 0);
    LOG("exec: %s", (char *)cmd.data);
    if (verbose) fprintf(stderr, "  %s\n", (char *)cmd.data);
    buf_free(&cmd);
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return -1; }
    if (pid == 0) {
        execv(argv[0], argv);
        perror(argv[0]);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    if (WIFEXITED(st)) {
        LOG("tool exit %d", WEXITSTATUS(st));
        return WEXITSTATUS(st);
    }
    return -1;
}

static char *strip_ext(const char *path, const char *ext) {
    size_t n = strlen(path);
    size_t e = strlen(ext);
    char *s = xstrdup(path);
    if (n > e && strcmp(path + n - e, ext) == 0) s[n - e] = 0;
    return s;
}

static int assemble_to(const char *myas, const char *target_arg, int verbose,
                       const char *sfile, const char *ofile) {
    char *args[8];
    int k = 0;
    args[k++] = (char *)myas;
    args[k++] = (char *)target_arg;
    if (verbose) args[k++] = (char *)"-v";
    args[k++] = (char *)"-o";
    args[k++] = (char *)ofile;
    args[k++] = (char *)sfile;
    args[k] = NULL;
    return run_tool(args, verbose);
}

static int compile_file(const Target *t, const char *in, const char *sfile,
                        int verbose, int opt) {
    size_t srclen = 0;
    char *src = read_file(in, &srclen);
    if (!src) {
        fprintf(stderr, "mycc: cannot read %s\n", in);
        return 1;
    }
    CC cc;
    memset(&cc, 0, sizeof cc);
    cc.opt = opt;
    if (cc_parse(&cc, src, in) != 0) {
        fprintf(stderr, "mycc: parse failed for %s\n", in);
        free(src);
        return 1;
    }
    free(src);
    return cc_emit_assembly(&cc, t, sfile);
}

static int run_cpp(const char *mycpp, const char *in, const char *outfile,
                   const char *const *inc, int ninc,
                   const char *const *defs, int ndef,
                   const char *const *undefs, int nundef, int verbose) {
    char *args[160];
    int k = 0;
    args[k++] = (char *)mycpp;
    args[k++] = (char *)"-E";
    for (int i = 0; i < ninc && k < 150; i++) {
        args[k++] = (char *)"-I";
        args[k++] = (char *)inc[i];
    }
    for (int i = 0; i < ndef && k < 150; i++) {
        args[k++] = (char *)"-D";
        args[k++] = (char *)defs[i];
    }
    for (int i = 0; i < nundef && k < 150; i++) {
        args[k++] = (char *)"-U";
        args[k++] = (char *)undefs[i];
    }
    if (outfile) {
        args[k++] = (char *)"-o";
        args[k++] = (char *)outfile;
    }
    args[k++] = (char *)in;
    args[k] = NULL;
    return run_tool(args, verbose);
}

static char *derive_i(const char *sfile) {
    size_t n = strlen(sfile);
    char *p;
    if (n > 2 && !strcmp(sfile + n - 2, ".s")) {
        p = (char *)xmalloc(n + 2);
        memcpy(p, sfile, n - 2);
        strcpy(p + n - 2, ".i");
    } else {
        p = (char *)xmalloc(n + 3);
        sprintf(p, "%s.i", sfile);
    }
    return p;
}

int main(int argc, char **argv) {
    const Target *t = target_from_argv0(argv[0], "cc");
    const char *tn = NULL;
    const char *out = NULL;
    int do_c = 0, do_s = 0, do_E = 0, verbose = 0, nostdlib = 0, opt = 0;
    const char *inputs[64];
    int ninputs = 0;
    const char *incdirs[32];
    const char *defs[32];
    const char *undefs[32];
    int ninc = 0, ndef = 0, nundef = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--target") && i + 1 < argc) tn = argv[++i];
        else if (starts_with(a, "--target=")) tn = a + 9;
        else if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-c")) do_c = 1;
        else if (!strcmp(a, "-S")) do_s = 1;
        else if (!strcmp(a, "-E")) do_E = 1;
        else if (!strcmp(a, "-v")) verbose = 1;
        else if (!strcmp(a, "-nostdlib")) nostdlib = 1;
        else if (!strcmp(a, "-O0")) opt = 0;
        else if (!strcmp(a, "-O") || !strcmp(a, "-O1") || !strcmp(a, "-O2") ||
                 !strcmp(a, "-O3") || !strcmp(a, "-Os")) opt = 1;
        else if (!strcmp(a, "-I") && i + 1 < argc) {
            if (ninc < 32) incdirs[ninc++] = argv[++i];
        } else if (starts_with(a, "-I") && a[2]) {
            if (ninc < 32) incdirs[ninc++] = a + 2;
        } else if (!strcmp(a, "-D") && i + 1 < argc) {
            if (ndef < 32) defs[ndef++] = argv[++i];
        } else if (starts_with(a, "-D") && a[2]) {
            if (ndef < 32) defs[ndef++] = a + 2;
        } else if (!strcmp(a, "-U") && i + 1 < argc) {
            if (nundef < 32) undefs[nundef++] = argv[++i];
        } else if (starts_with(a, "-U") && a[2]) {
            if (nundef < 32) undefs[nundef++] = a + 2;
        }
        else if (!strcmp(a, "--version")) {
            printf("mycc (%s %s) default target=%s\n", MYTOOL_NAME, MYTOOL_VERSION,
                   t ? t->name : "x86_64");
            printf("supported targets:");
            for (int k = 0; k < ARCH_COUNT; k++)
                printf(" %s", arch_name(k));
            printf("\n");
            return 0;
        } else if (!strcmp(a, "-dumpmachine")) {
            const Target *dt = tn ? target_by_name(tn) : t;
            printf("%s\n", dt ? dt->triple : "x86_64-linux-myos");
            return 0;
        } else if (!strcmp(a, "-dumpversion") || !strcmp(a, "-dumpfullversion")) {
            printf("%s\n", MYTOOL_VERSION);
            return 0;
        } else if (!strcmp(a, "-print-multiarch")) {
            const Target *dt = tn ? target_by_name(tn) : t;
            printf("%s\n", dt ? dt->triple : "x86_64-linux-myos");
            return 0;
        } else if (!strcmp(a, "--help")) {
            printf("usage: mycc [options] file.c [more.c | more.o | lib.a]\n"
                   "  -E              preprocess only\n"
                   "  -S              compile to assembly only\n"
                   "  -c              compile and assemble, do not link\n"
                   "  -o FILE         output file\n"
                   "  -I DIR          add include directory\n"
                   "  -D NAME[=VAL]   define a macro\n"
                   "  -U NAME         undefine a macro\n"
                   "  -O0 / -O1       disable/enable the IR peephole optimizer\n"
                   "  --target=ARCH   x86_64 aarch64 riscv64 loongarch64 linxisa\n"
                   "  -nostdlib       do not link crt objects or libmyc\n"
                   "  -dumpmachine    print the target triple\n"
                   "  -dumpversion    print the toolchain version\n"
                   "  -v              show commands\n");
            return 0;
        } else if (a[0] == '-' && a[1]) {
            if (starts_with(a, "-O") || starts_with(a, "-g") ||
                starts_with(a, "-W") || starts_with(a, "-I") ||
                starts_with(a, "-D") || starts_with(a, "-std=") ||
                starts_with(a, "-f") || starts_with(a, "-m") ||
                !strcmp(a, "-no-pie") || !strcmp(a, "-static") ||
                !strcmp(a, "-pipe") || !strcmp(a, "-pthread")) {
                /* accepted for GCC compatibility */
            } else {
                fprintf(stderr, "mycc: unknown option %s\n", a);
                return 1;
            }
        } else {
            if (ninputs >= 64) {
                fprintf(stderr, "mycc: too many input files\n");
                return 1;
            }
            inputs[ninputs++] = a;
        }
    }
    if (tn) t = target_by_name(tn);
    if (!t) t = &tgt_x86_64;
    if (!ninputs) {
        fprintf(stderr, "mycc: no input file (try --help)\n");
        return 1;
    }
    if (out && ninputs > 1 && (do_c || do_s || do_E)) {
        fprintf(stderr, "mycc: -o with multiple inputs is only valid when linking\n");
        return 1;
    }
    log_open("mycc", t->name);
    LOG("command line begins for %s target=%s inputs=%d", MYTOOL_NAME, t->name,
        ninputs);

    char *bindir = self_dir();
    char *mycpp = path_join(bindir, "mycpp");
    char *myas = path_join(bindir, "myas");
    char *myld = path_join(bindir, "myld");
    /* Search the toolchain's own include directory for <stdio.h>-style
     * headers, in both source-tree (build/bin -> ../include) and installed
     * (bin -> ../include) layouts. */
    char *toolroot = xstrdup(bindir);
    {
        char *slash = strrchr(toolroot, '/');
        if (slash) *slash = 0;
    }
    static char inc_src[1100], inc_pkg[1100];
    snprintf(inc_src, sizeof inc_src, "%s/../sysinclude", toolroot);
    snprintf(inc_pkg, sizeof inc_pkg, "%s/sysinclude", toolroot);
    const char *allinc[64];
    int nall = 0;
    if (file_exists(inc_src) && nall < 64) allinc[nall++] = inc_src;
    if (file_exists(inc_pkg) && nall < 64) allinc[nall++] = inc_pkg;
    for (int i = 0; i < ninc && nall < 64; i++) allinc[nall++] = incdirs[i];
    static char targ[64];
    snprintf(targ, sizeof targ, "--target=%s", t->name);

    char *linkobjs[64];
    int nlinkobjs = 0;
    int rc = 0;

    for (int i = 0; i < ninputs; i++) {
        const char *in = inputs[i];
        if (ends_with(in, ".c")) {
            char *base = strip_ext(in, ".c");
            char *sfile = NULL, *ofile = NULL;
            if (do_E) {
                if (run_cpp(mycpp, in, out,  allinc, nall, defs, ndef, undefs,
                            nundef, verbose) != 0) {
                    fprintf(stderr, "mycc: preprocessor failed for %s\n", in);
                    rc = 1;
                } else if (out) {
                    fprintf(stderr, "mycc: wrote %s\n", out);
                }
                free(base);
                if (rc) break;
                continue;
            }
            if (do_s) {
                if (out) sfile = xstrdup(out);
                else {
                    sfile = (char *)xmalloc(strlen(base) + 8);
                    sprintf(sfile, "%s.s", base);
                }
                char *pfile = derive_i(sfile);
                if (run_cpp(mycpp, in, pfile,  allinc, nall, defs, ndef,
                            undefs, nundef, verbose) != 0) {
                    fprintf(stderr, "mycc: preprocessor failed for %s\n", in);
                    rc = 1;
                    break;
                }
                if (compile_file(t, pfile, sfile, verbose, opt) != 0) {
                    rc = 1;
                    break;
                }
                fprintf(stderr, "mycc: wrote %s\n", sfile);
                free(pfile);
                free(base); free(sfile);
                continue;
            }
            if (do_c && out) {
                /* Keep the intermediate assembly next to the requested
                 * object file instead of polluting the source tree. */
                ofile = xstrdup(out);
                size_t n = strlen(out);
                size_t cut = (n > 2 && !strcmp(out + n - 2, ".o")) ? n - 2 : n;
                sfile = (char *)xmalloc(cut + strlen(t->name) + 8);
                snprintf(sfile, cut + strlen(t->name) + 8, "%.*s.%s.s", (int)cut,
                         out, t->name);
            } else {
                sfile = (char *)xmalloc(strlen(base) + strlen(t->name) + 8);
                sprintf(sfile, "%s.%s.s", base, t->name);
                if (do_c) {
                    ofile = (char *)xmalloc(strlen(base) + 4);
                    sprintf(ofile, "%s.o", base);
                } else {
                    ofile = (char *)xmalloc(strlen(base) + strlen(t->name) + 8);
                    sprintf(ofile, "%s.%s.o", base, t->name);
                }
            }
            char *pfile = derive_i(sfile);
            if (run_cpp(mycpp, in, pfile,  allinc, nall, defs, ndef, undefs,
                        nundef, verbose) != 0) {
                fprintf(stderr, "mycc: preprocessor failed for %s\n", in);
                rc = 1;
                break;
            }
            if (compile_file(t, pfile, sfile, verbose, opt) != 0) { rc = 1; break; }
            free(pfile);
            LOG("generated %s", sfile);
            if (assemble_to(myas, targ, verbose, sfile, ofile) != 0) {
                fprintf(stderr, "mycc: assembler failed for %s\n", in);
                rc = 1;
                break;
            }
            if (do_c) fprintf(stderr, "mycc: wrote %s\n", ofile);
            else linkobjs[nlinkobjs++] = ofile;
            free(base);
            free(sfile);
            if (!do_c) { /* ofile kept for linker */ }
        } else if (ends_with(in, ".i")) {
            char *base = strip_ext(in, ".i");
            if (do_E) {
                size_t l = 0;
                char *d = read_file(in, &l);
                if (!d) { rc = 1; break; }
                if (out) { write_file(out, d, l); fprintf(stderr, "mycc: wrote %s\n", out); }
                else fwrite(d, 1, l, stdout);
                free(d);
                free(base);
                continue;
            }
            char *sfile, *ofile;
            if (do_s) {
                sfile = out ? xstrdup(out) : (char *)xmalloc(strlen(base) + 8);
                if (!out) sprintf(sfile, "%s.s", base);
                if (compile_file(t, in, sfile, verbose, opt) != 0) { rc = 1; break; }
                fprintf(stderr, "mycc: wrote %s\n", sfile);
                free(base); free(sfile);
                continue;
            }
            if (do_c && out) {
                ofile = xstrdup(out);
                size_t n = strlen(out);
                size_t cut = (n > 2 && !strcmp(out + n - 2, ".o")) ? n - 2 : n;
                sfile = (char *)xmalloc(cut + strlen(t->name) + 8);
                snprintf(sfile, cut + strlen(t->name) + 8, "%.*s.%s.s", (int)cut,
                         out, t->name);
            } else {
                sfile = (char *)xmalloc(strlen(base) + strlen(t->name) + 8);
                sprintf(sfile, "%s.%s.s", base, t->name);
                if (do_c) {
                    ofile = (char *)xmalloc(strlen(base) + 4);
                    sprintf(ofile, "%s.o", base);
                } else {
                    ofile = (char *)xmalloc(strlen(base) + strlen(t->name) + 8);
                    sprintf(ofile, "%s.%s.o", base, t->name);
                }
            }
            if (compile_file(t, in, sfile, verbose, opt) != 0) { rc = 1; break; }
            if (assemble_to(myas, targ, verbose, sfile, ofile) != 0) {
                fprintf(stderr, "mycc: assembler failed for %s\n", in);
                rc = 1;
                break;
            }
            if (do_c) fprintf(stderr, "mycc: wrote %s\n", ofile);
            else linkobjs[nlinkobjs++] = ofile;
            free(base); free(sfile);
        } else if (ends_with(in, ".s")) {
            if (do_s) {
                fprintf(stderr, "mycc: input is already assembly: %s\n", in);
                rc = 1;
                break;
            }
            char *base = strip_ext(in, ".s");
            char *ofile;
            if (do_c && out) ofile = xstrdup(out);
            else {
                ofile = (char *)xmalloc(strlen(base) + strlen(t->name) + 8);
                sprintf(ofile, "%s.%s.o", base, t->name);
            }
            if (assemble_to(myas, targ, verbose, in, ofile) != 0) {
                fprintf(stderr, "mycc: assembler failed for %s\n", in);
                rc = 1;
                break;
            }
            if (do_c) fprintf(stderr, "mycc: wrote %s\n", ofile);
            else linkobjs[nlinkobjs++] = ofile;
            free(base);
        } else if (ends_with(in, ".o") || ends_with(in, ".a")) {
            if (do_c || do_s || do_E) {
                fprintf(stderr, "mycc: %s cannot be used with -c/-S\n", in);
                rc = 1;
                break;
            }
            linkobjs[nlinkobjs++] = (char *)in;
        } else {
            fprintf(stderr, "mycc: unknown input type: %s\n", in);
            rc = 1;
            break;
        }
    }
    if (rc || do_s || do_c || do_E) {
        log_close();
        return rc;
    }
    if (nlinkobjs == 0) {
        fprintf(stderr, "mycc: no input objects to link\n");
        log_close();
        return 1;
    }

    /* link */
    char *root = xstrdup(bindir);
    {
        char *slash = strrchr(root, '/');
        if (slash) *slash = 0;
    }
    char crtdir[1024], lib[1024];
    snprintf(crtdir, sizeof crtdir, "%s/lib/crt/%s", root, t->name);
    snprintf(lib, sizeof lib, "%s/lib/libmyc-%s.a", root, t->name);
    const char *afile = out ? out : "a.out";
    char *linkargs[64];
    int j = 0;
    linkargs[j++] = myld;
    linkargs[j++] = targ;
    if (verbose) linkargs[j++] = (char *)"-v";
    linkargs[j++] = (char *)"-o";
    linkargs[j++] = (char *)afile;
    static char p1[1100], p2[1100], p3[1100], p4[1100], p5[1100];
    if (!nostdlib) {
        snprintf(p1, sizeof p1, "%s/Scrt1.o", crtdir);
        snprintf(p2, sizeof p2, "%s/crti.o", crtdir);
        snprintf(p3, sizeof p3, "%s/crtbeginS.o", crtdir);
        linkargs[j++] = p1;
        linkargs[j++] = p2;
        linkargs[j++] = p3;
    }
    for (int i = 0; i < nlinkobjs && j < 56; i++) linkargs[j++] = linkobjs[i];
    if (!nostdlib) {
        snprintf(p4, sizeof p4, "%s/crtendS.o", crtdir);
        snprintf(p5, sizeof p5, "%s/crtn.o", crtdir);
        linkargs[j++] = p4;
        linkargs[j++] = p5;
        linkargs[j++] = lib;
        for (int q = 0; q < j; q++) {
            const char *x = linkargs[q];
            if (ends_with(x, ".o") || ends_with(x, ".a")) {
                if (!file_exists(x)) {
                    fprintf(stderr,
                            "mycc: missing runtime file %s\n"
                            "      run 'make crt' from the toolchain root first\n",
                            x);
                    log_close();
                    return 1;
                }
            }
        }
    }
    linkargs[j] = NULL;
    rc = run_tool(linkargs, verbose);
    if (rc != 0) {
        fprintf(stderr, "mycc: linker failed (%d)\n", rc);
        log_close();
        return 1;
    }
    fprintf(stderr, "mycc: wrote %s\n", afile);
    LOG("link complete: %s", afile);
    log_close();
    return 0;
}
