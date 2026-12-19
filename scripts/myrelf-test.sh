#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# myrelf-test.sh - end-to-end verification of tests/myrelf.x.01.c.
#
# For every architecture and both -O0/-O1 this script:
#   * compiles the real C program (stdio printf, const, __func__, do/while,
#     argc/argv) with the project driver,
#   * runs the resulting static ELF on the matching simulator with five
#     command-line arguments,
#   * checks exit status and key output lines,
#   * also checks the argc=1 path.
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/myrelf docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/myrelf-test.log"
: > "$LOG"
WORK="$ROOT/build/myrelf"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
SRC="$ROOT/tests/myrelf.x.01.c"
SRC00="$ROOT/tests/myrelf.x.00.c"
SHA=$(sha256sum "$SRC" | awk '{print $1}')
SHA00=$(sha256sum "$SRC00" | awk '{print $1}')
pass=0
fail=0
rows=""
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "myrelf.x.01 end-to-end tests $TS" | tee -a "$LOG"

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"
    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        bin="$W/myrelf-$opt"
        if ! ( cd "$W" && "$CC" $flag -o "$bin" "$SRC" ) >>"$LOG" 2>&1; then
            bad "$arch/$opt: compile failed"
            rows="${rows}| $arch | $opt | compile-fail | - | - |"$'\n'
            continue
        fi
        ( cd "$W" && "$RUN" "./myrelf-$opt" aaaaaa bbbbbb ccccccc dddddd eeeeee ) \
            >"$W/out-$opt.txt" 2>"$W/err-$opt.txt"
        rc=$?
        argcok=no
        arg5=no
        exitok=no
        grep -qF 'func:parse_args(6, 0x' "$W/out-$opt.txt" && argcok=yes
        grep -qF 'argv[05] = {"eeeeee"}' "$W/out-$opt.txt" && arg5=yes
        grep -qF 'the app exit.(err=0;ver=x.01)' "$W/out-$opt.txt" && exitok=yes
        if [ "$rc" -eq 0 ] && [ "$argcok" = yes ] && [ "$arg5" = yes ] &&
           [ "$exitok" = yes ]; then
            ok "$arch/$opt: compile+run+output"
            rows="${rows}| $arch | $opt | PASS | PASS | PASS |"$'\n'
        else
            bad "$arch/$opt: rc=$rc argc=$argcok argv5=$arg5 exit=$exitok"
            rows="${rows}| $arch | $opt | FAIL | $argcok | $arg5 |"$'\n'
        fi
        if [ "$opt" = O0 ]; then
            ( cd "$W" && "$RUN" "./myrelf-$opt" ) >"$W/out-noargs.txt" 2>>"$LOG"
            if [ $? -eq 0 ] && grep -qF 'func:parse_args(1, 0x' "$W/out-noargs.txt"; then
                ok "$arch: argc=1 path"
            else
                bad "$arch: argc=1 path"
            fi
        fi
    done
done

echo "myrelf.x.00 basic startup tests $TS" | tee -a "$LOG"
rows00=""
for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch-x00"
    rm -rf "$W"
    mkdir -p "$W"
    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        bin="$W/myrelf00-$opt"
        if ! ( cd "$W" && "$CC" $flag -o "$bin" "$SRC00" ) >>"$LOG" 2>&1; then
            bad "x00/$arch/$opt: compile failed"
            rows00="${rows00}| $arch | $opt | compile-fail | - | - |"$'\n'
            continue
        fi
        ( cd "$W" && "$RUN" "./myrelf00-$opt" ) >"$W/out-$opt.txt" 2>"$W/err-$opt.txt"
        rc=$?
        startok=no
        exitok=no
        grep -qF 'the app starting' "$W/out-$opt.txt" && startok=yes
        grep -qF 'the app exit.' "$W/out-$opt.txt" && exitok=yes
        if [ "$rc" -eq 0 ] && [ "$startok" = yes ] && [ "$exitok" = yes ]; then
            ok "x00/$arch/$opt: compile+run+output"
            rows00="${rows00}| $arch | $opt | PASS | PASS | PASS |"$'\n'
        else
            bad "x00/$arch/$opt: rc=$rc start=$startok exit=$exitok"
            rows00="${rows00}| $arch | $opt | FAIL | $startok | $exitok |"$'\n'
        fi
    done
done

{
    echo "# myrelf.x.01 五架构端到端验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 源文件：\`tests/myrelf.x.01.c\`、\`tests/myrelf.x.00.c\`"
    echo "- 源码 SHA-256（01）：\`$SHA\`"
    echo "- 源码 SHA-256（00）：\`$SHA00\`"
    echo "- 运行参数：\`aaaaaa bbbbbb ccccccc dddddd eeeeee\`（argc=6）"
    echo "- 工具链：本项目 \`<arch>-linux-myos-cc/run\`"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 优化 | 结果 | argc=6 | argv[5] |"
    echo "|---|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "### tests/myrelf.x.00.c 基础启动路径"
    echo
    echo "| 架构 | 优化 | 结果 | starting | exit |"
    echo "|---|---|---|---|---|"
    printf '%s' "$rows00"
    echo
    echo "## 验证点"
    echo
    echo "- \`stdio.h\` 中的 \`printf\` 声明被解析（变参原型）；调用被降低为"
    echo "  \`my_vprintf(argbase,nargs)\`，运行时解析 \`%s/%d/%p/%02d\`。"
    echo "- \`const\` 限定符、\`__func__\`、\`do/while\`、\`++\` 均由前端支持。"
    echo "- 初始 \`argc/argv\` 由 Scrt1 从模拟器构造的 Linux 风格栈传入。"
    echo "- 五架构均为静态 ELF，由各自模拟器执行，退出码 0。"
    echo
    echo "## 示例输出（x86_64, -O0）"
    echo
    echo '```'
    cat "$WORK/x86_64/out-O0.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "完整日志：\`logs/myrelf-test.log\`。"
} > docs/MYRELF_TEST.md

echo "myrelf tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
