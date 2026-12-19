#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# runtime-lib-test.sh - libmyc string/stdlib/ctype/printf coverage test.
#
# Compiles tests/rtlib.c with the project driver for all five ISAs at
# -O0/-O1, runs it on the matching simulator, and checks exit status and
# formatted output.  BINDIR overrides the tool directory (release verify).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/rtlib docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/runtime-lib-test.log"
: > "$LOG"
WORK="$ROOT/build/rtlib"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
SRC="$ROOT/tests/rtlib.c"
SHA=$(sha256sum "$SRC" | awk '{print $1}')
HEAP_SRC="$ROOT/tests/rtlib_heap.c"
HEAP_SHA=$(sha256sum "$HEAP_SRC" | awk '{print $1}')
pass=0
fail=0
rows=""
heap_rows=""
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "runtime library tests $TS" | tee -a "$LOG"

check_out() { # file
    grep -qF 'num=-42 u=42 x=ff X=FF o=10 w=    7 z=00007' "$1" &&
    grep -qF 's=hi c=Z p=0x0 l=-5' "$1" &&
    grep -qF 'null=[(null)] left=[3    ] hex8=[0000002a]' "$1" &&
    grep -qF 'rtlib ok (42)' "$1"
}

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"
    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        bin="$W/rtlib-$opt"
        if ! ( cd "$W" && "$CC" $flag -o "$bin" "$SRC" ) >>"$LOG" 2>&1; then
            bad "$arch/$opt: compile/link failed"
            rows="${rows}| $arch | $opt | FAIL(compile) | - |"$'\n'
            continue
        fi
        "$RUN" "$bin" >"$W/out-$opt.txt" 2>"$W/err-$opt.txt"
        rc=$?
        if [ "$rc" -eq 0 ] && check_out "$W/out-$opt.txt"; then
            ok "$arch/$opt: runtime library output"
            rows="${rows}| $arch | $opt | PASS | PASS |"$'\n'
        else
            bad "$arch/$opt: rc=$rc"
            rows="${rows}| $arch | $opt | FAIL | FAIL |"$'\n'
        fi
    done
done

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch"
    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        bin="$W/rtlib-heap-$opt"
        if ! ( cd "$W" && "$CC" $flag -o "$bin" "$HEAP_SRC" ) >>"$LOG" 2>&1; then
            bad "$arch/$opt: heap test compile/link failed"
            heap_rows="${heap_rows}| $arch | $opt | FAIL(compile) | - |"$'\n'
            continue
        fi
        "$RUN" "$bin" >"$W/heap-out-$opt.txt" 2>"$W/heap-err-$opt.txt"
        rc=$?
        if [ "$rc" -eq 0 ] && grep -qF 'heap ok' "$W/heap-out-$opt.txt"; then
            ok "$arch/$opt: heap allocator output"
            heap_rows="${heap_rows}| $arch | $opt | PASS | PASS |"$'\n'
        else
            bad "$arch/$opt: heap test rc=$rc"
            heap_rows="${heap_rows}| $arch | $opt | FAIL | FAIL |"$'\n'
        fi
    done
done

{
    echo "# libmyc 基础运行时库验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 测试源：\`tests/rtlib.c\`、\`tests/rtlib_heap.c\`"
    echo "- 源码 SHA-256：\`$SHA\`（rtlib.c）、\`$HEAP_SHA\`（rtlib_heap.c）"
    echo "- 覆盖：string.h（mem*/str*）、stdlib.h（malloc/calloc/realloc/free、"
    echo "  atoi/strtol、abs/labs、rand/srand、exit/abort 声明）、ctype.h、"
    echo "  stdint/stddef/stdbool/limits，以及 printf 的 %d/%u/%x/%X/%o/%s/%c/%p、"
    echo "  %5d/%05d/%-5d/%08x 与返回值计数；堆测试覆盖空闲链表复用、块拆分与"
    echo "  相邻块合并、calloc 乘法溢出检查、realloc 增缩/失败保留原块、"
    echo "  double-free 与大量分配释放后 brk 不持续增长。"
    echo
    echo "## 结果（tests/rtlib.c）"
    echo
    echo "| 架构 | 优化 | 编译链接 | 运行/输出 |"
    echo "|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "## 结果（tests/rtlib_heap.c）"
    echo
    echo "| 架构 | 优化 | 编译链接 | 运行/输出 |"
    echo "|---|---|---|---|"
    printf '%s' "$heap_rows"
    echo
    echo "## 示例输出（x86_64, -O0）"
    echo
    echo '```'
    cat "$WORK/x86_64/out-O0.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "堆测试示例输出：\`$(cat "$WORK/x86_64/heap-out-O0.txt" 2>/dev/null || echo missing)\`"
    echo
    echo "完整日志：\`logs/runtime-lib-test.log\`。"
} > docs/RUNTIME_LIB.md

echo "runtime library tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
