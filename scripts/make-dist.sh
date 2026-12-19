#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# make-dist.sh - build a relocatable release tarball and verify it by
# extracting the package and running its self-contained verify.sh.
#
# Deliverables:
#   dist/multiisa-toolchain-0.7.0.tar.gz
#   dist/SHA256SUMS
#   docs/RELEASE_TEST.md
#   logs/release-test.log
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
VERSION=$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.7.0)
NAME="multiisa-toolchain-$VERSION"
STAGE="dist/stage/$NAME"
TARBALL="dist/$NAME.tar.gz"
LOG="$ROOT/logs/release-test.log"

mkdir -p dist logs docs
: > "$LOG"
echo "===== release build $NAME $(date '+%Y-%m-%d %H:%M:%S %z') =====" | tee -a "$LOG"

# 1. Build everything with the host compiler.
if ! make -s all >>"$LOG" 2>&1; then
    echo "build failed, see $LOG" >&2
    exit 1
fi

# 2. Stage the relocatable tree.
rm -rf dist/stage dist/release-test
mkdir -p "$STAGE"/{bin,lib,share/doc,tests,scripts,logs,docs,examples}
cp -a build/bin/. "$STAGE/bin/"
cp -a build/lib/. "$STAGE/lib/"
cp README.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.md "$STAGE/"
cp docs/LANGUAGE.md docs/ARCHITECTURE.md docs/ISA_SUBSETS.md docs/LINKER.md \
   docs/EMULATOR.md docs/CRT.md "$STAGE/docs/"
[ -f docs/CRT_TEST.md ] && cp docs/CRT_TEST.md "$STAGE/docs/"
[ -f docs/ISA_COVERAGE.md ] && cp docs/ISA_COVERAGE.md "$STAGE/docs/"
[ -f docs/LINXISA_COMPLETENESS.md ] && cp docs/LINXISA_COMPLETENESS.md "$STAGE/docs/"
[ -f docs/LINXISA_OFFICIAL_GAP.md ] && cp docs/LINXISA_OFFICIAL_GAP.md "$STAGE/docs/"
[ -d docs/linxisa ] && mkdir -p "$STAGE/docs/linxisa" && cp -a docs/linxisa/. "$STAGE/docs/linxisa/"
[ -f docs/TEST_REPORT.md ] && cp docs/TEST_REPORT.md "$STAGE/docs/"
[ -f docs/SANITIZER_TEST.md ] && cp docs/SANITIZER_TEST.md "$STAGE/docs/"
[ -f docs/MYRELF_TEST.md ] && cp docs/MYRELF_TEST.md "$STAGE/docs/"
[ -f docs/MYRELF2_TEST.md ] && cp docs/MYRELF2_TEST.md "$STAGE/docs/"
[ -f docs/MYRELF3_TEST.md ] && cp docs/MYRELF3_TEST.md "$STAGE/docs/"
[ -f docs/MYRELF4_TEST.md ] && cp docs/MYRELF4_TEST.md "$STAGE/docs/"
[ -f docs/GCC_COMPAT.md ] && cp docs/GCC_COMPAT.md "$STAGE/docs/"
[ -f docs/GCC_ADVANCED.md ] && cp docs/GCC_ADVANCED.md "$STAGE/docs/"
[ -f docs/RUNTIME_LIB.md ] && cp docs/RUNTIME_LIB.md "$STAGE/docs/"
mkdir -p "$STAGE/docs/isa"
cp docs/isa/*.txt "$STAGE/docs/isa/" 2>/dev/null || true
cp -a build/examples/. "$STAGE/examples/"
cp -a tests/. "$STAGE/tests/"
cp -a sysinclude "$STAGE/"
cp scripts/run-tests.sh scripts/make-dist.sh scripts/isa-coverage.sh \
   scripts/linxisa-completeness.sh scripts/negative-tests.sh \
   scripts/link-tests.sh scripts/runtime-tests.sh \
   scripts/runtime-lib-test.sh scripts/myrelf-test.sh \
   scripts/myrelf2-test.sh scripts/myrelf3-test.sh scripts/myrelf4-test.sh \
   scripts/gcc-compat-test.sh \
   scripts/gcc-advanced-test.sh \
   scripts/crt-tests.sh scripts/docs-sync.sh \
   "$STAGE/scripts/"
cp build/test-results.tsv "$STAGE/docs/test-results.tsv" 2>/dev/null || true
echo "$VERSION" > "$STAGE/VERSION"

# Strip debug info as a second line of defence against build-machine paths
# embedded by the host compiler.
if command -v strip >/dev/null 2>&1; then
    find "$STAGE/bin" -maxdepth 1 -type f -exec strip --strip-debug {} + \
        2>/dev/null || true
fi

# Refuse to package if any staged file still contains the build root or
# the builder's home directory.
LEAK_PATTERNS=(-F -e "$ROOT")
if [ -n "${HOME:-}" ] && [ "${HOME%/}" != "" ]; then
    LEAK_PATTERNS+=(-e "${HOME%/}/")
fi
LEAKS=$(grep -rla "${LEAK_PATTERNS[@]}" "$STAGE" 2>/dev/null || true)
if [ -n "$LEAKS" ]; then
    echo "ERROR: build-machine paths leaked into release stage:" >&2
    printf '%s\n' "$LEAKS" >&2
    exit 1
fi

cat > "$STAGE/verify.sh" <<'EOS'
#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Self-contained release verification: compile, link and run tests/myapp.c
# for every architecture using only the packaged toolchain.
set -u
ROOT=$(cd "$(dirname "$0")" && pwd)
cd "$ROOT"
export MULTIISA_LOGDIR="$ROOT/logs"
mkdir -p logs verify-work
pass=0
fail=0
ARCHS="x86_64 aarch64 riscv64 loongarch64 linxisa"
for arch in $ARCHS; do
    triple="${arch}-linux-myos"
    CC="$ROOT/bin/${triple}-cc"
    RUN="$ROOT/bin/${triple}-run"
    READELF="$ROOT/bin/${triple}-readelf"
    SIZE="$ROOT/bin/${triple}-size"
    W="$ROOT/verify-work/$arch"
    LOG="$ROOT/logs/verify-$arch.log"
    rm -rf "$W"; mkdir -p "$W"
    cp "$ROOT/tests/myapp.c" "$W/"
    : > "$LOG"
    ok=yes
    for f in Scrt1.o crti.o crtbeginS.o crtendS.o crtn.o; do
        [ -f "$ROOT/lib/crt/$arch/$f" ] || { ok=no; echo "missing $f" >>"$LOG"; }
    done
    [ -f "$ROOT/lib/libmyc-$arch.a" ] || { ok=no; echo "missing libmyc" >>"$LOG"; }
    if ! ( cd "$W" && "$CC" -c -o myapp.o myapp.c ) >>"$LOG" 2>&1; then ok=no; fi
    [ -f "$W/myapp.o" ] || ok=no
    if ! ( cd "$W" && "$CC" -o myapp myapp.o ) >>"$LOG" 2>&1; then ok=no; fi
    out=""
    rc=127
    if [ -f "$W/myapp" ]; then
        out=$( cd "$W" && "$RUN" myapp 2>>"$LOG" )
        rc=$?
    fi
    expected="Hello from multiisa toolchain!
math ok"
    if [ "$out" != "$expected" ] || [ "$rc" -ne 0 ]; then ok=no; fi
    if [ "$arch" = "x86_64" ] && [ -f "$W/myapp" ]; then
        nout=$( cd "$W" && ./myapp 2>>"$LOG" )
        nrc=$?
        { [ "$nout" = "$expected" ] && [ "$nrc" -eq 0 ]; } || ok=no
        echo "native exit=$nrc ok=$([ "$nout" = "$expected" ] && echo yes || echo no)" >>"$LOG"
    fi
    # -O1: same output, no larger text
    o1out=""
    o1rc=127
    t0=0
    t1=0
    if ( cd "$W" && "$CC" -O1 -c -o myapp_o1.o myapp.c && \
         "$CC" -O1 -o myapp_o1 myapp_o1.o ) >>"$LOG" 2>&1; then
        o1out=$( cd "$W" && "$RUN" myapp_o1 2>>"$LOG" )
        o1rc=$?
        t0=$("$SIZE" "$W/myapp.o" | awk '{print $1}')
        t1=$("$SIZE" "$W/myapp_o1.o" | awk '{print $1}')
    fi
    { [ "$o1out" = "$expected" ] && [ "$o1rc" -eq 0 ] && \
      [ "${t1:-0}" -le "${t0:-0}" ]; } || ok=no
    echo "O1 exit=$o1rc text_o0=$t0 text_o1=$t1" >>"$LOG"

    # preprocessor: include dir, -D, conditionals
    cp -r "$ROOT/tests/include" "$W/" 2>/dev/null || ok=no
    cp "$ROOT/tests/pp.c" "$W/" 2>/dev/null || ok=no
    ppout=""
    pprc=127
    if ( cd "$W" && "$CC" -Iinclude -DCMDLINE -c -o pp.o pp.c && \
         "$CC" -Iinclude -DCMDLINE -o pp pp.o ) >>"$LOG" 2>&1; then
        ppout=$( cd "$W" && "$RUN" pp 2>>"$LOG" )
        pprc=$?
    fi
    { [ "$ppout" = "preprocessor ok" ] && [ "$pprc" -eq 0 ]; } || ok=no
    echo "cpp exit=$pprc stdout=<<<$ppout>>>" >>"$LOG"

    # CRT startup chain: constructors, destructors, __environ/getenv
    cp "$ROOT/tests/ctor.c" "$ROOT/tests/environ.c" "$W/" 2>/dev/null || ok=no
    ctorout=""
    ctorrc=127
    if ( cd "$W" && "$CC" -o ctor ctor.c ) >>"$LOG" 2>&1; then
        ctorout=$( cd "$W" && "$RUN" ctor 2>>"$LOG" )
        ctorrc=$?
    fi
    ctor_expected="ctor: early
ctor: late
main: g=15
dtor: fini2
dtor: fini"
    { [ "$ctorout" = "$ctor_expected" ] && [ "$ctorrc" -eq 0 ]; } || ok=no
    echo "ctor exit=$ctorrc stdout=<<<$ctorout>>>" >>"$LOG"
    envout=""
    envrc=127
    if ( cd "$W" && "$CC" -o environ environ.c ) >>"$LOG" 2>&1; then
        envout=$( cd "$W" && "$RUN" environ 2>>"$LOG" )
        envrc=$?
    fi
    { [ "$envout" = "environ: MYOS=1" ] && [ "$envrc" -eq 0 ]; } || ok=no
    echo "environ exit=$envrc stdout=<<<$envout>>>" >>"$LOG"

    # exit() must run .fini destructors before terminating.
    cp "$ROOT/tests/exitdtor.c" "$W/" 2>/dev/null || ok=no
    exitout=""
    exitrc=127
    if ( cd "$W" && "$CC" -o exitdtor exitdtor.c ) >>"$LOG" 2>&1; then
        exitout=$( cd "$W" && "$RUN" exitdtor 2>>"$LOG" )
        exitrc=$?
    fi
    exit_expected="main: calling exit
exit: dtor"
    { [ "$exitout" = "$exit_expected" ] && [ "$exitrc" -eq 7 ]; } || ok=no
    echo "exitdtor exit=$exitrc stdout=<<<$exitout>>>" >>"$LOG"

    # extended ISA coverage test (assembly -> ELF -> simulator)
    case "$arch" in
        x86_64) ISASRC="tests/isa/x86_64_ext.s" ;;
        aarch64) ISASRC="tests/isa/aarch64_ext.s" ;;
        riscv64) ISASRC="tests/isa/riscv64_ext.s" ;;
        loongarch64) ISASRC="tests/isa/loongarch64_ext.s" ;;
        linxisa) ISASRC="tests/linxisa/all_insns.s" ;;
    esac
    if [ -f "$ROOT/$ISASRC" ]; then
        AS="$ROOT/bin/${triple}-as"
        LD="$ROOT/bin/${triple}-ld"
        if ( "$AS" -o "$W/isa.o" "$ROOT/$ISASRC" &&
             "$LD" -o "$W/isa" "$W/isa.o" ) >>"$LOG" 2>&1; then
            "$RUN" "$W/isa" >>"$LOG" 2>&1
            irc=$?
            [ "$irc" -eq 0 ] || ok=no
            if [ "$arch" = "x86_64" ]; then
                "$W/isa" >>"$LOG" 2>&1
                [ $? -eq 0 ] || ok=no
            fi
            echo "extended ISA ($ISASRC) exit=$irc" >>"$LOG"
        else
            ok=no
            echo "extended ISA assemble/link failed ($ISASRC)" >>"$LOG"
        fi
    fi

    # Core C-language subset: arrays, structs, unsigned, switch/goto
    if ( cd "$W" && "$CC" -o lang_subset "$ROOT/tests/lang_subset.c" ) >>"$LOG" 2>&1; then
        "$RUN" "$W/lang_subset" >>"$LOG" 2>&1
        lang_rc=$?
        [ "$lang_rc" -eq 0 ] || ok=no
        echo "lang_subset language subset exit=$lang_rc" >>"$LOG"
        if ( cd "$W" && "$CC" -O1 -o lang_subset_o1 "$ROOT/tests/lang_subset.c" ) >>"$LOG" 2>&1; then
            "$RUN" "$W/lang_subset_o1" >>"$LOG" 2>&1
            lang_o1=$?
            [ "$lang_o1" -eq 0 ] || ok=no
            echo "lang_subset -O1 exit=$lang_o1" >>"$LOG"
        else
            ok=no
        fi
    else
        ok=no
        echo "lang_subset compile failed" >>"$LOG"
    fi

    # compressed (C) integer extension (RISC-V only; LinxISA v0.58 C
    # extension is not part of this teaching subset)
    if [ "$arch" = "riscv64" ]; then
        AS="$ROOT/bin/${triple}-as"
        LD="$ROOT/bin/${triple}-ld"
        if ( "$AS" -o "$W/cext.o" "$ROOT/tests/isa/rv_c_ext.s" &&
             "$LD" -o "$W/cext" "$W/cext.o" ) >>"$LOG" 2>&1; then
            "$RUN" "$W/cext" >>"$LOG" 2>&1
            crc=$?
            [ "$crc" -eq 0 ] || ok=no
            echo "compressed C ext exit=$crc" >>"$LOG"
        else
            ok=no
            echo "compressed C ext assemble/link failed" >>"$LOG"
        fi
    fi

    # LinxISA-specific negative checks in the package
    if [ "$arch" = "linxisa" ] && [ -f "$ROOT/tests/linxisa/rv_opcode_reject.s" ]; then
        if ( "$AS" -o "$W/rej.o" "$ROOT/tests/linxisa/rv_opcode_reject.s" &&
             "$LD" -o "$W/rej" "$W/rej.o" ) >>"$LOG" 2>&1; then
            "$RUN" "$W/rej" >>"$LOG" 2>&1
            rrc=$?
            [ "$rrc" -eq 125 ] || ok=no
            echo "LinxISA raw RISC-V opcode reject exit=$rrc (expected 125)" >>"$LOG"
        else
            ok=no
        fi
    fi

    if [ -f "$W/myapp" ]; then
        "$READELF" -h "$W/myapp" | grep -q "$arch" >>"$LOG" 2>&1 || ok=no
    fi
    {
        echo "arch=$arch ok=$ok exit=$rc"
        echo "stdout:"
        printf '%s\n' "$out"
    } >>"$LOG"
    if [ "$ok" = yes ]; then
        echo "[PASS] $arch: compile -> ELF -> simulate, output and exit status OK"
        pass=$((pass + 1))
    else
        echo "[FAIL] $arch: see logs/verify-$arch.log"
        fail=$((fail + 1))
    fi
done

# Assembler/linker error paths, using only the packaged tools (once).
if [ -x "$ROOT/scripts/negative-tests.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/negative-tests.sh" \
            >"$ROOT/logs/negative-verify.log" 2>&1; then
        echo "negative tests: PASS"
    else
        echo "negative tests: FAIL (see logs/negative-tests.log)"
        fail=$((fail + 1))
    fi
else
    echo "negative tests: SKIP (script missing)"
fi

# Multi-object/archive linking and binutils output (once).
if [ -x "$ROOT/scripts/link-tests.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/link-tests.sh" \
            >"$ROOT/logs/link-verify.log" 2>&1; then
        echo "linker/binutils tests: PASS"
    else
        echo "linker/binutils tests: FAIL (see logs/link-tests.log)"
        fail=$((fail + 1))
    fi
else
    echo "linker/binutils tests: SKIP (script missing)"
fi

# Emulator/runtime behaviour (once): argc/argv, file I/O, brk, W^X trap.
if [ -x "$ROOT/scripts/runtime-tests.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/runtime-tests.sh" \
            >"$ROOT/logs/runtime-verify.log" 2>&1; then
        echo "runtime/emulator tests: PASS"
    else
        echo "runtime/emulator tests: FAIL (see logs/runtime-tests.log)"
        fail=$((fail + 1))
    fi
else
    echo "runtime/emulator tests: SKIP (script missing)"
fi

# libmyc string/stdlib/ctype/printf coverage (once).
if [ -x "$ROOT/scripts/runtime-lib-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/runtime-lib-test.sh" \
            >"$ROOT/logs/runtime-lib-verify.log" 2>&1; then
        echo "runtime library tests: PASS"
    else
        echo "runtime library tests: FAIL (see logs/runtime-lib-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "runtime library tests: SKIP (script missing)"
fi

# Real C program (tests/myrelf.x.01.c) through all five ISAs.
if [ -x "$ROOT/scripts/myrelf-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/myrelf-test.sh" \
            >"$ROOT/logs/myrelf-verify.log" 2>&1; then
        echo "myrelf.x.01 end-to-end: PASS"
    else
        echo "myrelf.x.01 end-to-end: FAIL (see logs/myrelf-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "myrelf.x.01 end-to-end: SKIP (script missing)"
fi

# Real C program (tests/myrelf.x.02.c): argc/argv/envp + 3-arg main.
if [ -x "$ROOT/scripts/myrelf2-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/myrelf2-test.sh" \
            >"$ROOT/logs/myrelf2-verify.log" 2>&1; then
        echo "myrelf.x.02 end-to-end: PASS"
    else
        echo "myrelf.x.02 end-to-end: FAIL (see logs/myrelf2-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "myrelf.x.02 end-to-end: SKIP (script missing)"
fi

# Variadic macros, variadic my_printf + vprintf, envp walk (x.03).
if [ -x "$ROOT/scripts/myrelf3-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/myrelf3-test.sh" \
            >"$ROOT/logs/myrelf3-verify.log" 2>&1; then
        echo "myrelf.x.03 end-to-end: PASS"
    else
        echo "myrelf.x.03 end-to-end: FAIL (see logs/myrelf3-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "myrelf.x.03 end-to-end: SKIP (script missing)"
fi

# Block scopes, escapes, ctype and hexdump-style reads (x.04).
if [ -x "$ROOT/scripts/myrelf4-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/myrelf4-test.sh" \
            >"$ROOT/logs/myrelf4-verify.log" 2>&1; then
        echo "myrelf.x.04 end-to-end: PASS"
    else
        echo "myrelf.x.04 end-to-end: FAIL (see logs/myrelf4-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "myrelf.x.04 end-to-end: SKIP (script missing)"
fi

# GCC compatibility: language features, optimizer and driver flags.
if [ -x "$ROOT/scripts/gcc-compat-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/gcc-compat-test.sh" \
            >"$ROOT/logs/gcc-compat-verify.log" 2>&1; then
        echo "GCC compatibility tests: PASS"
    else
        echo "GCC compatibility tests: FAIL (see logs/gcc-compat-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "GCC compatibility tests: SKIP (script missing)"
fi

# Advanced GCC/C features: function pointers, structs by value, variadics, FP.
if [ -x "$ROOT/scripts/gcc-advanced-test.sh" ]; then
    if BINDIR="$ROOT/bin" "$ROOT/scripts/gcc-advanced-test.sh" \
            >"$ROOT/logs/gcc-advanced-verify.log" 2>&1; then
        echo "GCC advanced-feature tests: PASS"
    else
        echo "GCC advanced-feature tests: FAIL (see logs/gcc-advanced-test.log)"
        fail=$((fail + 1))
    fi
else
    echo "GCC advanced-feature tests: SKIP (script missing)"
fi

echo "SUMMARY: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
EOS
chmod +x "$STAGE/verify.sh"

# 3. Package (pre-verification copy).
rm -f "$TARBALL"
tar --owner=0 --group=0 --numeric-owner -czf "$TARBALL" -C dist/stage "$NAME"
echo "packaged: $TARBALL" | tee -a "$LOG"

# 4. Extract and verify the actual tarball.
mkdir -p dist/release-test
tar -xzf "$TARBALL" -C dist/release-test
set +e
bash "dist/release-test/$NAME/verify.sh" 2>&1 | tee -a "$LOG"
VERIFY_RC=${PIPESTATUS[0]}
set -e
set +e

# 5. Release test report.
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
HOST=$(uname -srmo)
PRE_HASH=$(sha256sum "$TARBALL" | awk '{print $1}')
{
    echo "# Release Test Report"
    echo
    echo "- Generated: $TS"
    echo "- Package: \`$NAME.tar.gz\`"
    echo "- Version: $VERSION"
    echo "- Host: \`$HOST\`"
    echo "- Package SHA-256 (pre-report build): \`$PRE_HASH\`"
    echo "- Verification exit status: **$VERIFY_RC**"
    echo
    echo "## Method"
    echo
    echo "The tarball was unpacked into a clean directory and its own"
    echo "\`verify.sh\` was executed.  The script uses only packaged binaries"
    echo "(no host compiler) to compile \`tests/myapp.c\` to \`myapp.o\`, link"
    echo "the static ELF with the packaged crt objects and \`libmyc-<arch>.a\`,"
    echo "run it on the packaged simulator, and compare stdout/exit status."
    echo "It then rebuilds with \`-O1\` (same output, \`.text\` must not grow),"
    echo "runs \`tests/pp.c\` with \`-Iinclude -DCMDLINE\` for the preprocessor,"
    echo "and assembles/links/executes \`tests/isa/<arch>_ext.s\` (or"
    echo "\`tests/linxisa/all_insns.s\` for LinxISA) to validate the packaged"
    echo "extended instruction coverage.  For LinxISA it additionally checks"
    echo "that a raw RISC-V opcode is rejected with status 125."
    echo
    echo "## Verification output"
    echo
    echo '```'
    grep -E '^\[(PASS|FAIL)\]|^SUMMARY:' "$LOG" || true
    echo '```'
    echo
    echo "## Extended ISA coverage in the package"
    echo
    for a in x86_64 aarch64 riscv64 loongarch64 linxisa; do
        if [ -f "docs/isa/$a.txt" ]; then
            echo "- $a: $(wc -l < "docs/isa/$a.txt") unique mnemonics exercised and executed"
        fi
    done
    echo
    echo "Full matrix: \`docs/ISA_COVERAGE.md\`."
    echo "LinxISA-specific audit: \`docs/LINXISA_COMPLETENESS.md\`."
    echo
    echo "## Package contents"
    echo
    echo '```'
    tar -tzf "$TARBALL" | sed 's#^[^/]*/##' | grep -v '^$' | sort | head -80
    echo '```'
    echo
    echo "All tool logs from this run are in \`logs/\` inside the package and"
    echo "in the project's \`logs/release-test.log\`."
} > docs/RELEASE_TEST.md

# 6. Include the report, rebuild the final tarball, write checksums.
cp docs/RELEASE_TEST.md "$STAGE/docs/"
cp docs/RELEASE_TEST.md dist/RELEASE_TEST.md
rm -f "$TARBALL"
tar --owner=0 --group=0 --numeric-owner -czf "$TARBALL" -C dist/stage "$NAME"
( cd dist && LC_ALL=C sha256sum *.tar.gz > SHA256SUMS )
# Archive this release next to previous ones; history is never pruned by
# `make clean`.  releases/SHA256SUMS covers every archived tarball.
mkdir -p "$ROOT/releases"
cp -f "$ROOT"/dist/*.tar.gz "$ROOT/releases/"
( cd "$ROOT/releases" && LC_ALL=C sha256sum *.tar.gz > SHA256SUMS )
echo "release archive: $ROOT/releases" | tee -a "$LOG"
echo "final package: $TARBALL" | tee -a "$LOG"
cat releases/SHA256SUMS | tee -a "$LOG"
echo "release test report: docs/RELEASE_TEST.md" | tee -a "$LOG"
exit "$VERIFY_RC"
