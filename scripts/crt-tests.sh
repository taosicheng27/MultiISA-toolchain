#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# crt-tests.sh - verifies the glibc/gcc-style startup chain:
#
#   _start (Scrt1) -> __libc_start_main -> _init -> ctors -> main
#                                         -> dtors -> _fini -> my_exit
#
# For each architecture it builds tests/ctor.c and tests/environ.c, runs
# them on the matching simulator, checks the exact constructor/destructor
# ordering and __environ/getenv results, and inspects the ELF section and
# symbol tables for .init/.fini and the startup symbols.
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/crt docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/crt-tests.log"
: >"$LOG"
WORK="$ROOT/build/crt"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
pass=0
fail=0
rows=""
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "crt startup tests $TS" | tee -a "$LOG"

sec_size() { # readelf-output section-name
    awk -v s="$2" '$3 == s { print $7; exit }' "$1"
}

check_ctor_output() { # file
    [ "$(cat "$1")" = "ctor: early
ctor: late
main: g=15
dtor: fini2
dtor: fini" ]
}

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    READELF="$BINDIR/${arch}-linux-myos-readelf"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"
    arch_ok=yes
    detail=""

    # ---- constructors / destructors ---------------------------------
    if ! ( cd "$W" && "$CC" -c -o ctor.o "$ROOT/tests/ctor.c" ) >>"$LOG" 2>&1; then
        bad "$arch: compile ctor.c"
        arch_ok=no
        detail="compile"
    elif ! ( cd "$W" && "$CC" -o ctor ctor.o ) >>"$LOG" 2>&1; then
        bad "$arch: link ctor.o"
        arch_ok=no
        detail="link"
    else
        "$RUN" "$W/ctor" >"$W/ctor.out" 2>"$W/ctor.err"
        rc=$?
        if [ "$rc" -eq 0 ] && check_ctor_output "$W/ctor.out"; then
            ok "$arch: ctor/dtor order and exit status"
        else
            bad "$arch: ctor run rc=$rc output=[$(tr '\n' '|' <"$W/ctor.out")]"
            arch_ok=no
            detail="run"
        fi
    fi

    # Compiler must place ctor/dtor calls in non-empty .init/.fini.
    "$READELF" -S "$W/ctor.o" >"$W/ctor.secs" 2>>"$LOG" || true
    ci=$(sec_size "$W/ctor.secs" ".init")
    cf=$(sec_size "$W/ctor.secs" ".fini")
    if [ -n "$ci" ] && [ -n "$cf" ] && (( ci > 0 )) && (( cf > 0 )); then
        ok "$arch: compiler emitted .init/$ci .fini/$cf fragments"
    else
        bad "$arch: missing ctor (.init=$ci) or dtor (.fini=$cf) fragment"
        arch_ok=no
        detail="sections"
    fi

    # Executable must keep both executable sections.
    if [ -f "$W/ctor" ]; then
        "$READELF" -S "$W/ctor" >"$W/exe.secs" 2>>"$LOG" || true
        ei=$(sec_size "$W/exe.secs" ".init")
        ef=$(sec_size "$W/exe.secs" ".fini")
        if [ -n "$ei" ] && [ -n "$ef" ] && (( ei > 0 )) && (( ef > 0 )); then
            ok "$arch: executable .init/$ei .fini/$ef present"
        else
            bad "$arch: executable lacks .init ($ei) or .fini ($ef)"
            arch_ok=no
            detail="sections"
        fi
        "$READELF" -s "$W/ctor" >"$W/exe.syms" 2>>"$LOG" || true
        for sym in _start _init _fini __libc_start_main __environ environ main; do
            if ! grep -q "[[:space:]]${sym}$" "$W/exe.syms"; then
                bad "$arch: startup symbol $sym missing"
                arch_ok=no
                detail="symbols"
            fi
        done
        grep -q "[[:space:]]_init$" "$W/exe.syms" &&
            grep -q "[[:space:]]_fini$" "$W/exe.syms" &&
            ok "$arch: startup symbols present"
    fi

    # ---- __environ / getenv -----------------------------------------
    if ! ( cd "$W" && "$CC" -o environ "$ROOT/tests/environ.c" ) >>"$LOG" 2>&1; then
        bad "$arch: compile/link environ.c"
        arch_ok=no
        detail="environ"
    else
        "$RUN" "$W/environ" >"$W/env.out" 2>"$W/env.err"
        rc=$?
        if [ "$rc" -eq 0 ] && grep -qx "environ: MYOS=1" "$W/env.out"; then
            ok "$arch: __environ/getenv"
        else
            bad "$arch: environ rc=$rc output=[$(tr '\n' '|' <"$W/env.out")]"
            arch_ok=no
            detail="environ"
        fi
    fi

    # ---- exit() runs the destructor chain ---------------------------
    if ! ( cd "$W" && "$CC" -o exitdtor "$ROOT/tests/exitdtor.c" ) >>"$LOG" 2>&1; then
        bad "$arch: compile/link exitdtor.c"
        arch_ok=no
        detail="exit"
    else
        "$RUN" "$W/exitdtor" >"$W/exit.out" 2>"$W/exit.err"
        rc=$?
        if [ "$rc" -eq 7 ] && [ "$(cat "$W/exit.out")" = "main: calling exit
exit: dtor" ]; then
            ok "$arch: exit() runs destructors (status 7)"
        else
            bad "$arch: exit() rc=$rc output=[$(tr '\n' '|' <"$W/exit.out")]"
            arch_ok=no
            detail="exit"
        fi
    fi

    if [ "$arch_ok" = yes ]; then
        rows="${rows}| $arch | PASS | PASS | PASS | PASS | PASS | PASS |"$'\n'
    else
        rows="${rows}| $arch | FAIL($detail) | FAIL | FAIL | FAIL | FAIL | FAIL |"$'\n'
    fi
done

{
    echo "# CRT 启动链验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 测试源：\`tests/ctor.c\`、\`tests/environ.c\`、\`tests/exitdtor.c\`"
    echo "- 链路：\`_start(Scrt1) → __libc_start_main → _init → ctors → main"
    echo "  → dtors → _fini → my_exit\`"
    echo "- 链接顺序：\`Scrt1.o crti.o crtbeginS.o app.o crtendS.o crtn.o"
    echo "  libmyc-<arch>.a\`"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 构造/析构顺序 | .init/.fini 片段 | 可执行文件节 | 启动符号 | __environ | exit() 析构 |"
    echo "|---|---|---|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "构造顺序期望：\`ctor: early\` → \`ctor: late\` → \`main: g=15\` →"
    echo "\`dtor: fini2\` → \`dtor: fini\`（析构按声明逆序，模拟 glibc"
    echo "\`.fini_array\` 反向遍历）；环境变量期望：\`environ: MYOS=1\`；"
    echo "\`exit(7)\` 期望先输出 \`exit: dtor\` 再以状态 7 退出。"
    echo
    echo "日志：\`logs/crt-tests.log\`，工作目录：\`build/crt/<arch>/\`。"
} >docs/CRT_TEST.md

echo "crt startup tests: $pass passed, $fail failed" | tee -a "$LOG"
[ "$fail" -eq 0 ]
