#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# run-tests.sh - end-to-end test suite for the MultiISA teaching toolchain.
#
# For every architecture it:
#   1. verifies the required crt objects exist,
#   2. compiles tests/myapp.c to myapp.o with the per-architecture driver,
#   3. links a static ELF executable using myapp.o + crt + libmyc,
#   4. runs it in the matching instruction-set simulator and checks output,
#   5. repeats for tests/arith.c (exit status) and tests/ptr.c (byte loads).
#
# All tool logs go to ./logs (MULTIISA_LOGDIR).  A Markdown report is
# written to docs/TEST_REPORT.md.
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
VERSION=$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.7.0)
ARCHS="x86_64 aarch64 riscv64 loongarch64 linxisa"

mkdir -p logs build/testwork docs
export MULTIISA_LOGDIR="$ROOT/logs"
SUITE_LOG="$ROOT/logs/test-suite.log"
RESULTS="$ROOT/build/test-results.tsv"
ROWS="$ROOT/build/test-report-rows.md"
: > "$SUITE_LOG"
: > "$RESULTS"
: > "$ROWS"

TS=$(date '+%Y-%m-%d %H:%M:%S %z')
echo "MultiISA toolchain test suite $VERSION - $TS" | tee -a "$SUITE_LOG"

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    echo "[build] make all" | tee -a "$SUITE_LOG"
    if ! make -s all SANITIZE="${SANITIZE:-0}" >>"$SUITE_LOG" 2>&1; then
        echo "build failed; see $SUITE_LOG" >&2
        exit 1
    fi
fi

pass=0
fail=0
arch_rows=""

for arch in $ARCHS; do
    triple="${arch}-linux-myos"
    CC="$ROOT/build/bin/${triple}-cc"
    RUN="$ROOT/build/bin/${triple}-run"
    READELF="$ROOT/build/bin/${triple}-readelf"
    NM="$ROOT/build/bin/${triple}-nm"
    OBJDUMP="$ROOT/build/bin/${triple}-objdump"
    SIZE="$ROOT/build/bin/${triple}-size"
    AS="$ROOT/build/bin/${triple}-as"
    LD="$ROOT/build/bin/${triple}-ld"
    case "$arch" in
        x86_64) ISASRC="tests/isa/x86_64_ext.s" ;;
        aarch64) ISASRC="tests/isa/aarch64_ext.s" ;;
        riscv64) ISASRC="tests/isa/riscv64_ext.s" ;;
        loongarch64) ISASRC="tests/isa/loongarch64_ext.s" ;;
        linxisa) ISASRC="tests/linxisa/all_insns.s" ;;
    esac
    W="$ROOT/build/testwork/$arch"
    LOG="$ROOT/logs/test-${arch}.log"
    rm -rf "$W"
    mkdir -p "$W"
    cp tests/*.c "$W"/
    cp -r tests/include "$W"/
    : > "$LOG"

    {
        echo "===== test $arch ($triple) $TS ====="
        echo "cc=$CC"
        echo "run=$RUN"
    } >>"$LOG"

    # 1. required build products
    crt_ok=yes
    crt_missing=""
    for f in Scrt1.o crti.o crtbeginS.o crtendS.o crtn.o; do
        if [ ! -f "$ROOT/build/lib/crt/$arch/$f" ]; then
            crt_ok=no
            crt_missing="$crt_missing $f"
        fi
    done
    if [ ! -f "$ROOT/build/lib/libmyc-${arch}.a" ]; then
        crt_ok=no
        crt_missing="$crt_missing libmyc-${arch}.a"
    fi
    echo "[$arch] crt objects: $crt_ok$crt_missing" >>"$LOG"

    # 2. compile myapp.c -> myapp.o
    obj_ok=no
    if ( cd "$W" && "$CC" -c -o myapp.o myapp.c ) >>"$LOG" 2>&1 && \
       [ -f "$W/myapp.o" ]; then
        obj_ok=yes
    fi
    echo "[$arch] myapp.o: $obj_ok" >>"$LOG"

    # 3. link myapp.o -> myapp
    link_ok=no
    if [ "$obj_ok" = yes ] && \
       ( cd "$W" && "$CC" -o myapp myapp.o ) >>"$LOG" 2>&1 && \
       [ -f "$W/myapp" ]; then
        link_ok=yes
    fi
    echo "[$arch] myapp link: $link_ok" >>"$LOG"

    # 4. simulate
    myapp_out=""
    myapp_rc=127
    if [ "$link_ok" = yes ]; then
        myapp_out=$( cd "$W" && "$RUN" myapp 2>>"$LOG" )
        myapp_rc=$?
    fi
    expected="Hello from multiisa toolchain!
math ok"
    native="-"
    myapp_ok=FAIL
    if [ "$myapp_out" = "$expected" ] && [ "$myapp_rc" -eq 0 ]; then
        myapp_ok=PASS
    fi
    if [ "$arch" = "x86_64" ]; then
        native="FAIL"
        native_out=$( cd "$W" && ./myapp 2>>"$LOG" )
        native_rc=$?
        [ "$native_out" = "$expected" ] && [ "$native_rc" -eq 0 ] && native=PASS
        echo "[$arch] native stdout=<<<$native_out>>> exit=$native_rc status=$native" >>"$LOG"
    fi
    {
        echo "[$arch] myapp stdout: <<<"
        printf '%s\n' "$myapp_out"
        echo ">>> exit=$myapp_rc status=$myapp_ok (native=$native)"
    } >>"$LOG"

    # 5. arithmetic test (expect exit 0)
    arith_rc=127
    if ( cd "$W" && "$CC" -c -o arith.o arith.c && "$CC" -o arith arith.o ) \
        >>"$LOG" 2>&1; then
        arith_out=$( cd "$W" && "$RUN" arith 2>>"$LOG" )
        arith_rc=$?
        echo "[$arch] arith stdout=<<<$arith_out>>> exit=$arith_rc" >>"$LOG"
    else
        echo "[$arch] arith build failed" >>"$LOG"
    fi
    arith_ok=FAIL
    [ "$arith_rc" -eq 0 ] && arith_ok=PASS

    # 6. pointer/byte test (expect "Hi!")
    ptr_rc=127
    ptr_out=""
    if ( cd "$W" && "$CC" -c -o ptr.o ptr.c && "$CC" -o ptr ptr.o ) \
        >>"$LOG" 2>&1; then
        ptr_out=$( cd "$W" && "$RUN" ptr 2>>"$LOG" )
        ptr_rc=$?
        echo "[$arch] ptr stdout=<<<$ptr_out>>> exit=$ptr_rc" >>"$LOG"
    else
        echo "[$arch] ptr build failed" >>"$LOG"
    fi
    ptr_ok=FAIL
    [ "$ptr_out" = "Hi!" ] && [ "$ptr_rc" -eq 0 ] && ptr_ok=PASS

    # 6a. initialized globals / global string pointer (expect "G")
    globals_rc=127
    globals_out=""
    if ( cd "$W" && "$CC" -c -o globals.o globals.c && "$CC" -o globals globals.o ) \
        >>"$LOG" 2>&1; then
        globals_out=$( cd "$W" && "$RUN" globals 2>>"$LOG" )
        globals_rc=$?
        echo "[$arch] globals stdout=<<<$globals_out>>> exit=$globals_rc" >>"$LOG"
    fi
    globals_ok=FAIL
    [ "$globals_out" = "G" ] && [ "$globals_rc" -eq 0 ] && globals_ok=PASS

    # 6a2. preprocessor test (include dir, -D, conditionals)
    pp_rc=127
    pp_out=""
    if ( cd "$W" && "$CC" -Iinclude -DCMDLINE -c -o pp.o pp.c && \
         "$CC" -Iinclude -DCMDLINE -o pp pp.o ) >>"$LOG" 2>&1; then
        pp_out=$( cd "$W" && "$RUN" pp 2>>"$LOG" )
        pp_rc=$?
        echo "[$arch] pp stdout=<<<$pp_out>>> exit=$pp_rc" >>"$LOG"
    fi
    pp_ok=FAIL
    [ "$pp_out" = "preprocessor ok" ] && [ "$pp_rc" -eq 0 ] && \
        [ -f "$W/pp.${arch}.i" ] && pp_ok=PASS
    echo "[$arch] preprocessed file pp.${arch}.i: $([ -f "$W/pp.${arch}.i" ] && echo yes || echo no)" >>"$LOG"

    # 6a3. -O1 optimizer: same behaviour, not larger text
    o1_rc=127
    o1_out=""
    t0=0
    t1=0
    if ( cd "$W" && \
         "$CC" -O0 -c -o myapp_o0.o myapp.c && "$CC" -O0 -o myapp_o0 myapp_o0.o && \
         "$CC" -O1 -c -o myapp_o1.o myapp.c && "$CC" -O1 -o myapp_o1 myapp_o1.o ) \
        >>"$LOG" 2>&1; then
        o1_out=$( cd "$W" && "$RUN" myapp_o1 2>>"$LOG" )
        o1_rc=$?
        t0=$("$SIZE" "$W/myapp_o0.o" | awk '{print $1}')
        t1=$("$SIZE" "$W/myapp_o1.o" | awk '{print $1}')
        echo "[$arch] O1 stdout=<<<$o1_out>>> exit=$o1_rc text_o0=$t0 text_o1=$t1" >>"$LOG"
    fi
    o1_ok=FAIL
    [ "$o1_out" = "$expected" ] && [ "$o1_rc" -eq 0 ] && \
        [ "${t1:-0}" -le "${t0:-0}" ] && o1_ok=PASS

    # 6b. negative tests: front-end rejection and undefined link
    neg_ok=FAIL
    bad_rejected=no
    if ( cd "$W" && "$CC" -c -o bad.o bad.c ) >>"$LOG" 2>&1; then
        bad_rejected=no
    else
        [ ! -f "$W/bad.o" ] && bad_rejected=yes
    fi
    undef_rejected=no
    if ( cd "$W" && "$CC" -c -o undef.o undef.c ) >>"$LOG" 2>&1; then
        if ! ( cd "$W" && "$CC" -o undef undef.o ) >>"$LOG" 2>&1; then
            undef_rejected=yes
        fi
    fi
    [ "$bad_rejected" = yes ] && [ "$undef_rejected" = yes ] && neg_ok=PASS
    echo "[$arch] negative: bad=$bad_rejected undef=$undef_rejected status=$neg_ok" >>"$LOG"

    # 6c. extended ISA-coverage assembly test
    isa_ok=FAIL
    mkdir -p "$ROOT/build/isa"
    if "$AS" -o "$ROOT/build/isa/$arch.o" "$ROOT/$ISASRC" >>"$LOG" 2>&1 && \
       "$LD" -o "$ROOT/build/isa/$arch" "$ROOT/build/isa/$arch.o" >>"$LOG" 2>&1; then
        "$RUN" "$ROOT/build/isa/$arch" >>"$LOG" 2>&1
        isa_rc=$?
        echo "[$arch] extended ISA test exit=$isa_rc ($ISASRC)" >>"$LOG"
        [ "$isa_rc" -eq 0 ] && isa_ok=PASS
        if [ "$arch" = "x86_64" ]; then
            "$ROOT/build/isa/$arch" >>"$LOG" 2>&1
            nrc=$?
            echo "[$arch] extended ISA native exit=$nrc" >>"$LOG"
            [ "$nrc" -eq 0 ] || isa_ok=FAIL
        fi
    else
        echo "[$arch] extended ISA assemble/link failed ($ISASRC)" >>"$LOG"
    fi

    # 6d. Core C-language subset (arrays/structs/unsigned/switch/goto)
    lang_ok=FAIL
    if ( cd "$W" && "$CC" -o lang_subset "$ROOT/tests/lang_subset.c" ) >>"$LOG" 2>&1; then
        "$RUN" "$W/lang_subset" >>"$LOG" 2>&1
        lang_rc=$?
        echo "[$arch] core language subset exit=$lang_rc" >>"$LOG"
        [ "$lang_rc" -eq 0 ] && lang_ok=PASS
        if [ "$arch" = "x86_64" ]; then
            "$W/lang_subset" >>"$LOG" 2>&1
            nlang=$?
            [ "$nlang" -eq 0 ] || lang_ok=FAIL
        fi
        if ( cd "$W" && "$CC" -O1 -o lang_subset_o1 "$ROOT/tests/lang_subset.c" ) >>"$LOG" 2>&1; then
            "$RUN" "$W/lang_subset_o1" >>"$LOG" 2>&1
            o1lang=$?
            [ "$o1lang" -eq 0 ] || lang_ok=FAIL
            echo "[$arch] lang_subset -O1 exit=$o1lang" >>"$LOG"
        else
            lang_ok=FAIL
        fi
    fi

    # 7. inspect with the binutils-like tools
    ins_ok=no
    if [ -f "$W/myapp" ]; then
        "$READELF" -h -l "$W/myapp" >>"$LOG" 2>&1 && \
        "$NM" "$W/myapp" >>"$LOG" 2>&1 && \
        "$OBJDUMP" "$W/myapp" >/dev/null 2>>"$LOG" && ins_ok=yes
    fi
    echo "[$arch] inspection tools: $ins_ok" >>"$LOG"

    verdict=FAIL
    if [ "$crt_ok" = yes ] && [ "$obj_ok" = yes ] && [ "$link_ok" = yes ] && \
       [ "$myapp_ok" = PASS ] && [ "$arith_ok" = PASS ] && \
       [ "$ptr_ok" = PASS ] && [ "$globals_ok" = PASS ] && \
       [ "$pp_ok" = PASS ] && [ "$o1_ok" = PASS ] && [ "$isa_ok" = PASS ] && \
       [ "$lang_ok" = PASS ] && [ "$neg_ok" = PASS ] && \
       [ "$ins_ok" = yes ] && [ "$native" != FAIL ]; then
        verdict=PASS
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
    fi

    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$arch" \
        "$crt_ok" "$obj_ok" "$myapp_rc" "$myapp_ok" "$arith_ok" "$ptr_ok" \
        "$globals_ok" "$pp_ok" "$o1_ok" "$isa_ok" "$lang_ok" "$neg_ok" "$native" \
        "$verdict" >>"$RESULTS"
    printf '| %s | %s | %s | %s | `%s` | %s | %s | %s | %s | %s | %s | %s | %s | %s | **%s** |\n' "$arch" \
        "$crt_ok" "$obj_ok" "$myapp_rc" "$myapp_ok" "$arith_ok" "$ptr_ok" \
        "$globals_ok" "$pp_ok" "$o1_ok" "$isa_ok" "$lang_ok" "$neg_ok" "$native" \
        "$verdict" >>"$ROWS"

    echo "[$arch] result=$verdict (myapp=$myapp_ok arith=$arith_ok ptr=$ptr_ok)" |
        tee -a "$SUITE_LOG"
done

# ---- ISA coverage report --------------------------------------------
cov_status=PASS
if [ "${SKIP_COVERAGE:-0}" != "1" ]; then
    if ! scripts/isa-coverage.sh >>"$SUITE_LOG" 2>&1; then
        cov_status=FAIL
    fi
fi
echo "ISA coverage: $cov_status" | tee -a "$SUITE_LOG"

# ---- dedicated LinxISA completeness audit ---------------------------
linx_status=PASS
if [ "${SKIP_LINXISA:-0}" != "1" ]; then
    if ! SKIP_BUILD=1 scripts/linxisa-completeness.sh >>"$SUITE_LOG" 2>&1; then
        linx_status=FAIL
    fi
fi
echo "LinxISA completeness: $linx_status" | tee -a "$SUITE_LOG"

# ---- assembler/linker error-path tests -------------------------------
neg_status=PASS
if [ "${SKIP_NEGATIVE:-0}" != "1" ]; then
    if ! scripts/negative-tests.sh >>"$SUITE_LOG" 2>&1; then
        neg_status=FAIL
    fi
fi
echo "Negative toolchain tests: $neg_status" | tee -a "$SUITE_LOG"

# ---- linker / binutils integration tests -----------------------------
link_status=PASS
if [ "${SKIP_LINK:-0}" != "1" ]; then
    if ! scripts/link-tests.sh >>"$SUITE_LOG" 2>&1; then
        link_status=FAIL
    fi
fi
echo "Linker/binutils tests: $link_status" | tee -a "$SUITE_LOG"

# ---- emulator / runtime behaviour tests ------------------------------
run_status=PASS
if [ "${SKIP_RUNTIME:-0}" != "1" ]; then
    if ! scripts/runtime-tests.sh >>"$SUITE_LOG" 2>&1; then
        run_status=FAIL
    fi
fi
echo "Runtime/emulator tests: $run_status" | tee -a "$SUITE_LOG"

# ---- libmyc runtime library coverage ---------------------------------
lib_status=PASS
if [ "${SKIP_RUNTIME_LIB:-0}" != "1" ]; then
    if ! scripts/runtime-lib-test.sh >>"$SUITE_LOG" 2>&1; then
        lib_status=FAIL
    fi
fi
echo "Runtime library tests: $lib_status" | tee -a "$SUITE_LOG"

# ---- glibc/gcc-style CRT startup chain --------------------------------
crt_status=PASS
if [ "${SKIP_CRT:-0}" != "1" ]; then
    if ! scripts/crt-tests.sh >>"$SUITE_LOG" 2>&1; then
        crt_status=FAIL
    fi
fi
echo "CRT startup chain tests: $crt_status" | tee -a "$SUITE_LOG"

# ---- real C program: myrelf.x.01 five-architecture flow --------------
myrelf_status=PASS
if [ "${SKIP_MYRELF:-0}" != "1" ]; then
    if ! scripts/myrelf-test.sh >>"$SUITE_LOG" 2>&1; then
        myrelf_status=FAIL
    fi
fi
echo "myrelf.x.01 end-to-end: $myrelf_status" | tee -a "$SUITE_LOG"

# ---- real C program: myrelf.x.02 (argc/argv/envp + 3-arg main) -------
myrelf2_status=PASS
if [ "${SKIP_MYRELF2:-0}" != "1" ]; then
    if ! scripts/myrelf2-test.sh >>"$SUITE_LOG" 2>&1; then
        myrelf2_status=FAIL
    fi
fi
echo "myrelf.x.02 end-to-end: $myrelf2_status" | tee -a "$SUITE_LOG"

# ---- real C program: myrelf.x.03 (variadic macros + vprintf) ---------
myrelf3_status=PASS
if [ "${SKIP_MYRELF3:-0}" != "1" ]; then
    if ! scripts/myrelf3-test.sh >>"$SUITE_LOG" 2>&1; then
        myrelf3_status=FAIL
    fi
fi
echo "myrelf.x.03 end-to-end: $myrelf3_status" | tee -a "$SUITE_LOG"

# ---- real C program: myrelf.x.04 (block scopes + escapes + ctype) ----
myrelf4_status=PASS
if [ "${SKIP_MYRELF4:-0}" != "1" ]; then
    if ! scripts/myrelf4-test.sh >>"$SUITE_LOG" 2>&1; then
        myrelf4_status=FAIL
    fi
fi
echo "myrelf.x.04 end-to-end: $myrelf4_status" | tee -a "$SUITE_LOG"

# ---- GCC compatibility: C features, optimizer, driver flags ----------
gcc_status=PASS
if [ "${SKIP_GCC_COMPAT:-0}" != "1" ]; then
    if ! scripts/gcc-compat-test.sh >>"$SUITE_LOG" 2>&1; then
        gcc_status=FAIL
    fi
fi
echo "GCC compatibility tests: $gcc_status" | tee -a "$SUITE_LOG"

# ---- advanced GCC/C features: fn ptrs, structs by value, variadics, FP --
gccadv_status=PASS
if [ "${SKIP_GCC_ADV:-0}" != "1" ]; then
    if ! scripts/gcc-advanced-test.sh >>"$SUITE_LOG" 2>&1; then
        gccadv_status=FAIL
    fi
fi
echo "GCC advanced-feature tests: $gccadv_status" | tee -a "$SUITE_LOG"

# ---- Markdown report -------------------------------------------------
linx_count=$(wc -l < build/isa/linxisa.mnemonics 2>/dev/null | tr -d ' ')
linx_count=${linx_count:-?}
{
    echo "# MultiISA Toolchain Test Report"
    echo
    echo "- Generated: $TS"
    echo "- Toolchain version: $VERSION"
    echo "- Host: \`$(uname -srmo)\`"
    echo "- Host compiler used only to build the tools: \`$(gcc --version | head -1)\`"
    echo "- Architectures: x86-64, AArch64 (ARMv8), RISC-V 64, LoongArch 64, LinxISA"
    echo
    echo "## Method"
    echo
    echo "For each target the suite used the per-architecture driver"
    echo "\`<triple>-cc\` to compile \`tests/myapp.c\` to \`myapp.o\`, linked a"
    echo "static ELF executable with \`Scrt1.o crti.o crtbeginS.o myapp.o"
    echo "crtendS.o crtn.o libmyc-<arch>.a\`, and executed it on the matching"
    echo "instruction-set simulator \`<triple>-run\`.  \`tests/arith.c\` checks"
    echo "arithmetic/global/loop semantics through its exit status, and"
    echo "\`tests/ptr.c\` checks byte loads and pointer arithmetic through stdout."
    echo "\`tests/bad.c\` and \`tests/undef.c\` verify that front-end errors and"
    echo "undefined external symbols are rejected (negative column)."
    echo "\`tests/globals.c\` checks initialized .data and a global string pointer."
    echo "\`tests/pp.c\` is compiled with \`-Iinclude -DCMDLINE\` and checks"
    echo "includes, object/function-like macros, conditionals and command-line defines."
    echo "The O1 column rebuilds myapp with \`-O1\`, runs it, and checks that"
    echo "the optimised \`.text\` size is not larger than the -O0 size."
    echo
    echo "## Result matrix"
    echo
    echo "| Architecture | crt set | myapp.o | myapp exit | myapp stdout | arith | ptr/byte | globals | cpp | O1 | ISA ext | C subset | negative | native | Verdict |"
    echo "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"
    cat "$ROWS"
    echo
    echo "Totals: **$pass passed, $fail failed**; extended ISA coverage: **$cov_status**;"
    echo "dedicated LinxISA completeness: **$linx_status**;"
    echo "assembler/linker negative tests: **$neg_status**;"
    echo "linker/binutils integration tests: **$link_status**;"
    echo "emulator/runtime tests: **$run_status**;"
    echo "libmyc runtime-library tests: **$lib_status**;"
    echo "CRT startup-chain tests: **$crt_status**;"
    echo "myrelf.x.01 five-arch end-to-end: **$myrelf_status**."
    echo "myrelf.x.02 (argc/argv/envp, 3-arg main): **$myrelf2_status**."
    echo "myrelf.x.03 (variadic macro log helper, variadic my_printf,"
    echo "vprintf, envp walk): **$myrelf3_status**."
    echo "myrelf.x.04 (block scopes, octal/ESC escapes, extended ctype,"
    echo "hexdump-style reads): **$myrelf4_status**."
    echo "GCC compatibility (?:, static/extern, struct init/assign, optimizer,"
    echo "driver flags): **$gcc_status**."
    echo "GCC advanced features (function pointers, struct/union by value,"
    echo "designated initializers, compound literals, general variadics, scalar"
    echo "soft-float add/sub/mul/div/compare/convert + %f): **$gccadv_status**."
    echo
    echo "libmyc string/stdlib/ctype/malloc and printf formatting are verified"
    echo "by \`scripts/runtime-lib-test.sh\` (report: \`docs/RUNTIME_LIB.md\`)."
    echo
    echo "The glibc/gcc-style startup chain (\`_start -> __libc_start_main ->"
    echo "_init -> __attribute__((constructor)) -> main -> destructor -> _fini\`)"
    echo "is verified on all five ISAs by \`scripts/crt-tests.sh\` (report:"
    echo "\`docs/CRT_TEST.md\`; design: \`docs/CRT.md\`)."
    echo
    echo "The real-program flow (\`tests/myrelf.x.01.c\`: stdio printf, const,"
    echo "\`__func__\`, do/while, argc/argv) is verified by"
    echo "\`scripts/myrelf-test.sh\` at -O0/-O1 on all five ISAs; report:"
    echo "\`docs/MYRELF_TEST.md\`."
    echo "The three-parameter main flow (\`tests/myrelf.x.02.c\`: argc, argv,"
    echo "envp, const-qualified pointer declarations, printf %p/%02d/%s) is"
    echo "verified by \`scripts/myrelf2-test.sh\` at -O0/-O1 on all five ISAs;"
    echo "report: \`docs/MYRELF2_TEST.md\`."
    echo "GCC-style C features (\`?:\`, \`static\`/\`extern\`/static locals,"
    echo "qualifiers, struct initialization and assignment, adjacent string"
    echo "literals), -O1 identities/constant branches/strength reduction, and"
    echo "GCC driver flags are covered by \`scripts/gcc-compat-test.sh\`"
    echo "(report: \`docs/GCC_COMPAT.md\`)."
    echo "Function pointers, struct/union by-value parameters and aggregate"
    echo "returns, designated initializers, compound literals, general variadic"
    echo "functions (stdarg.h) and scalar soft-float (\`double\`/\`float\`, \`%f\`) are"
    echo "covered by \`scripts/gcc-advanced-test.sh\` (report:"
    echo "\`docs/GCC_ADVANCED.md\`). Vector/SIMD extensions remain out of scope."
    echo "The per-architecture extended instruction-set tests are in"
    echo "\`tests/isa/\`; the generated coverage matrix and mnemonic baselines"
    echo "are in \`docs/ISA_COVERAGE.md\` and \`docs/isa/<arch>.txt\`."
    echo "Multi-object/archive linking, selective archive extraction, \`-u\` and"
    echo "\`-Map\` are covered by \`scripts/link-tests.sh\` (log:"
    echo "\`logs/link-tests.log\`); \`nm/objdump/readelf\` output is asserted there too."
    echo "Initial \`argc/argv\`, file I/O, \`brk\` and write-protection traps are"
    echo "covered by \`scripts/runtime-tests.sh\` (log: \`logs/runtime-tests.log\`)."
    echo "Assembler/linker error paths (bad registers, out-of-range immediates,"
    echo "branch-displacement overflow, undefined symbols) are covered by"
    echo "\`scripts/negative-tests.sh\`; logs are in \`logs/negative-tests.log\`."
    echo "The LinxISA-specific audit (${linx_count} official v0.58 scalar"
    echo "mnemonics, encoding-formula spot checks, RISC-V opcode rejection,"
    echo "negative tests) is in \`docs/LINXISA_COMPLETENESS.md\`."
    echo
    echo "## Artefacts"
    echo
    echo "- \`build/testwork/<arch>/myapp.o\` - compiled application object"
    echo "- \`build/testwork/<arch>/myapp\` - linked ELF executable"
    echo "- On x86-64 the same static ELF was additionally executed natively"
    echo "  by the Debian host kernel (column \`native\`), validating the ELF"
    echo "- \`logs/test-<arch>.log\` - full compiler/assembler/linker/simulator log"
    echo "- \`logs/test-suite.log\` - suite transcript"
    echo
    echo "## Notes"
    echo
    echo "- The simulators implement the instruction subset listed in"
    echo "  \`docs/ISA_SUBSETS.md\`; they are classroom models, not full ISA"
    echo "  emulators."
    echo "- LinxISA uses the official v0.58 32-bit scalar encodings from"
    echo "  \`isa/v0.58/opcodes/lx_32.opc\`; block/command/Tile, 48/64-bit"
    echo "  formats and the 16-bit C extension are outside this subset."
    echo
    echo "## Reproduction"
    echo
    echo '```'
    echo "make          # build tools, crt objects and libmyc"
    echo "make test     # rerun this suite"
    echo '```'
} > docs/TEST_REPORT.md

{
    echo "suite finished: PASS=$pass FAIL=$fail"
    echo "report: docs/TEST_REPORT.md"
} | tee -a "$SUITE_LOG"

[ "$fail" -eq 0 ] && [ "$cov_status" = PASS ] && [ "$linx_status" = PASS ] && \
    [ "$neg_status" = PASS ] && [ "$link_status" = PASS ] && \
    [ "$run_status" = PASS ] && [ "$lib_status" = PASS ] && \
    [ "$crt_status" = PASS ] && [ "$myrelf_status" = PASS ] && \
    [ "$myrelf2_status" = PASS ] && [ "$myrelf3_status" = PASS ] && \
    [ "$myrelf4_status" = PASS ] && \
    [ "$gcc_status" = PASS ] && [ "$gccadv_status" = PASS ]
