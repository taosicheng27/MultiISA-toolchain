#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# runtime-tests.sh - emulator/runtime behaviour tests.
#
# Per architecture this checks:
#   * argc/argv delivered through the initial stack and Scrt1
#   * open/read/lseek/close through libmyc wrappers
#   * brk heap growth and writability
#   * write protection on .rodata (trap cause 7)
#   * the expected exit status for wrong argument counts
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/runtime
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/runtime-tests.log"
: > "$LOG"
WORK="$ROOT/build/runtime"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
pass=0
fail=0
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "runtime/emulator tests $TS" | tee -a "$LOG"

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"

    # 1. argc/argv and stdout
    if ( cd "$W" && "$CC" -o args "$ROOT/tests/args.c" ) >>"$LOG" 2>&1; then
        out=$("$RUN" "$W/args" hi ok 2>>"$LOG")
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "hi" ]; then
            ok "$arch: argc/argv delivered (stdout=hi)"
        else
            bad "$arch: args rc=$rc out=<<<$out>>>"
        fi
        "$RUN" "$W/args" >>"$LOG" 2>&1
        [ $? -eq 1 ] && ok "$arch: argc=1 returns 1" ||
            bad "$arch: argc=1 wrong exit"
        "$RUN" "$W/args" hi >>"$LOG" 2>&1
        [ $? -eq 2 ] && ok "$arch: argc=2 returns 2" ||
            bad "$arch: argc=2 wrong exit"
    else
        bad "$arch: args.c compile failed"
    fi

    # 2. file I/O + brk
    printf 'OK\n' > "$W/data.txt"
    if ( cd "$W" && "$CC" -o sysio "$ROOT/tests/sysio.c" ) >>"$LOG" 2>&1; then
        out=$("$RUN" "$W/sysio" "$W/data.txt" 2>>"$LOG")
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "sysio ok" ]; then
            ok "$arch: open/read/lseek/close + brk"
        else
            bad "$arch: sysio rc=$rc out=<<<$out>>>"
        fi
    else
        bad "$arch: sysio.c compile failed"
    fi

    # 2b. stdin read
    if ( cd "$W" && "$CC" -o stdin "$ROOT/tests/stdin.c" ) >>"$LOG" 2>&1; then
        printf 'Z' | "$RUN" "$W/stdin" >>"$LOG" 2>&1
        rc=$?
        [ "$rc" -eq 0 ] && ok "$arch: read from stdin" ||
            bad "$arch: stdin read rc=$rc"
    else
        bad "$arch: stdin.c compile failed"
    fi

    # 3. .rodata write protection
    if ( cd "$W" && "$CC" -o perm "$ROOT/tests/perm.c" ) >>"$LOG" 2>&1; then
        "$RUN" "$W/perm" >"$W/perm.out" 2>"$W/perm.err"
        rc=$?
        if [ "$rc" -eq 125 ] && grep -q 'cause=7' "$W/perm.err"; then
            ok "$arch: write to .rodata traps (cause 7)"
        else
            bad "$arch: perm rc=$rc stderr=$(tail -1 "$W/perm.err")"
        fi
    else
        bad "$arch: perm.c compile failed"
    fi

    # 4. anonymous mmap/munmap/fstat
    if ( cd "$W" && "$CC" -o mmap "$ROOT/tests/syscall_mmap.c" ) >>"$LOG" 2>&1; then
        out=$("$RUN" "$W/mmap" 2>>"$LOG")
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "mmap ok" ]; then
            ok "$arch: mmap/munmap/fstat behavior"
        else
            bad "$arch: mmap rc=$rc out=<<<$out>>>"
        fi
    else
        bad "$arch: syscall_mmap.c compile failed"
    fi

    # 5. open flag semantics and file operations
    if ( cd "$W" && "$CC" -o fs "$ROOT/tests/syscall_fs.c" ) >>"$LOG" 2>&1; then
        FSD="$W/fsdir"
        rm -rf "$FSD"
        mkdir -p "$FSD"
        out=$( cd "$FSD" && "$RUN" "$W/fs" 2>>"$LOG" )
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "fs ok" ] &&
            [ "$(cat "$FSD/fs_test.tmp" 2>/dev/null)" = "AB" ]; then
            ok "$arch: open/trunc/append/excl/fstat semantics"
        else
            bad "$arch: fs rc=$rc out=<<<$out>>>"
        fi
    else
        bad "$arch: syscall_fs.c compile failed"
    fi

    # 6. --rootfs / --fs-ro / --fs-none isolation
    if ( cd "$W" && "$CC" -o guard "$ROOT/tests/syscall_guard.c" ) >>"$LOG" 2>&1; then
        R="$W/root"
        rm -rf "$R"
        mkdir -p "$R"
        printf 'guard\n' > "$R/hello.txt"
        out=$("$RUN" --rootfs "$R" "$W/guard" rw 2>>"$LOG")
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "guard rw ok" ] &&
            [ "$(cat "$R/new.txt" 2>/dev/null)" = "ok" ]; then
            ok "$arch: --rootfs read/write and path isolation"
        else
            bad "$arch: guard rw rc=$rc out=<<<$out>>>"
        fi
        rm -f "$R/new.txt"
        out=$("$RUN" --rootfs="$R" --fs-ro "$W/guard" ro 2>>"$LOG")
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "guard ro ok" ] && [ ! -e "$R/new.txt" ]; then
            ok "$arch: --rootfs=DIR --fs-ro rejects writes"
        else
            bad "$arch: guard ro rc=$rc out=<<<$out>>>"
        fi
        out=$("$RUN" --fs-none "$W/guard" none 2>>"$LOG")
        rc=$?
        if [ "$rc" -eq 0 ] && [ "$out" = "guard none ok" ]; then
            ok "$arch: --fs-none rejects every open"
        else
            bad "$arch: guard none rc=$rc out=<<<$out>>>"
        fi
    else
        bad "$arch: syscall_guard.c compile failed"
    fi

    # 7. access after munmap traps
    if ( cd "$W" && "$CC" -o trap "$ROOT/tests/syscall_unmap_trap.c" ) >>"$LOG" 2>&1; then
        "$RUN" "$W/trap" >"$W/trap.out" 2>"$W/trap.err"
        rc=$?
        if [ "$rc" -eq 125 ] && grep -q 'cause=7' "$W/trap.err"; then
            ok "$arch: access after munmap traps (cause 7)"
        else
            bad "$arch: unmap trap rc=$rc stderr=$(tail -1 "$W/trap.err")"
        fi
    else
        bad "$arch: syscall_unmap_trap.c compile failed"
    fi
done

echo "runtime tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
