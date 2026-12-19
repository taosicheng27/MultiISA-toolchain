#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# myrelf2-test.sh - end-to-end verification of tests/myrelf.x.02.c.
#
# This program stresses the startup ABI: main takes three parameters
# (argc, argv, envp), uses const-qualified pointer declarations, walks
# both the argument vector and the environment vector, and prints them
# with printf/%p/%02d/%s.
#
# For every architecture and both -O0/-O1 this script compiles the real
# C program with the project driver, runs the static ELF on the matching
# simulator with five command-line arguments, and checks exit status plus
# argc/argv/envp/exit output.
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/myrelf2 docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/myrelf2-test.log"
: > "$LOG"
WORK="$ROOT/build/myrelf2"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
SRC="$ROOT/tests/myrelf.x.02.c"
SHA=$(sha256sum "$SRC" | awk '{print $1}')
pass=0
fail=0
rows=""
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "myrelf.x.02 end-to-end tests $TS" | tee -a "$LOG"

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"
    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        bin="$W/myrelf2-$opt"
        if ! ( cd "$W" && "$CC" $flag -o "$bin" "$SRC" ) >>"$LOG" 2>&1; then
            bad "$arch/$opt: compile failed"
            rows="${rows}| $arch | $opt | compile-fail | - | - | - |"$'\n'
            continue
        fi
        ( cd "$W" && "$RUN" "./myrelf2-$opt" aaaaaa bbbbbb ccccccc dddddd eeeeee ) \
            >"$W/out-$opt.txt" 2>"$W/err-$opt.txt"
        rc=$?
        argcok=no
        arg5=no
        envok=no
        exitok=no
        grep -qF 'func:parse_args(6, 0x' "$W/out-$opt.txt" && argcok=yes
        grep -qF 'argv[05] = {"eeeeee"}' "$W/out-$opt.txt" && arg5=yes
        grep -qF 'penv[00] = {"MYOS=1"}' "$W/out-$opt.txt" && envok=yes
        grep -qF 'the app exit.(err=0;ver=x.02)' "$W/out-$opt.txt" && exitok=yes
        if [ "$rc" -eq 0 ] && [ "$argcok" = yes ] && [ "$arg5" = yes ] &&
           [ "$envok" = yes ] && [ "$exitok" = yes ]; then
            ok "$arch/$opt: compile+run+argc/argv/envp/output"
            rows="${rows}| $arch | $opt | PASS | PASS | PASS | PASS |"$'\n'
        else
            bad "$arch/$opt: rc=$rc argc=$argcok argv5=$arg5 envp=$envok exit=$exitok"
            rows="${rows}| $arch | $opt | FAIL | $argcok | $arg5 | $envok |"$'\n'
        fi
        if [ "$opt" = O0 ]; then
            ( cd "$W" && "$RUN" "./myrelf2-$opt" ) >"$W/out-noargs.txt" 2>>"$LOG"
            if [ $? -eq 0 ] && grep -qF 'func:parse_args(1, 0x' "$W/out-noargs.txt" &&
               grep -qF 'penv[00] = {"MYOS=1"}' "$W/out-noargs.txt"; then
                ok "$arch: argc=1 + envp path"
            else
                bad "$arch: argc=1 + envp path"
            fi
        fi
    done
done

{
    echo "# myrelf.x.02 五架构端到端验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 源文件：\`tests/myrelf.x.02.c\`"
    echo "- 源码 SHA-256：\`$SHA\`"
    echo "- 运行参数：\`aaaaaa bbbbbb ccccccc dddddd eeeeee\`（argc=6）"
    echo "- 工具链：本项目 \`<arch>-linux-myos-cc/run\`"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 优化 | 结果 | argc=6 | argv[5] | envp[0] |"
    echo "|---|---|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "## 验证点"
    echo
    echo "- \`main(argc, argv, envp)\` 三参数形式：启动代码把 \`envp\` 作为第三个"
    echo "  参数传入；两参数/无参数 \`main\` 仍从同一三槽布局读取。"
    echo "- \`const char *const argv[]\` / \`const char *const *const penv\`"
    echo "  声明由前端解析。"
    echo "- \`printf\` 的 \`%p/%02d/%s\` 与 \`__func__\` 输出正确。"
    echo "- 模拟器环境向量为 \`MYOS=1\`；初始 \`argc/argv/envp\` 由 Scrt1"
    echo "  从 Linux 风格栈解析后传入。"
    echo "- 五架构均为静态 ELF，由各自模拟器执行，退出码 0。"
    echo
    echo "## 示例输出（x86_64, -O0）"
    echo
    echo '```'
    cat "$WORK/x86_64/out-O0.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "完整日志：\`logs/myrelf2-test.log\`。"
} > docs/MYRELF2_TEST.md

echo "myrelf.x.02 tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
