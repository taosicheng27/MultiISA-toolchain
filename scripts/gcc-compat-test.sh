#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# gcc-compat-test.sh - GCC-style language, optimizer and driver coverage.
#
# Compiles tests/gcc_compat.c for all five ISAs at -O0/-O1 and checks:
#   * conditional operator ?: (including pointer/side-effect cases),
#   * static/extern storage, static locals, static inline,
#   * register/auto/volatile/const/restrict qualifiers,
#   * struct/union initialization lists and struct assignment,
#   * -O1 algebraic identities, constant branches and strength reduction,
#   * GCC-compatible driver flags (-std=/-Wall/-Wextra/-g/-O2/-f...),
#   * -dumpmachine / -dumpversion output.
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/gcc docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/gcc-compat-test.log"
: > "$LOG"
WORK="$ROOT/build/gcc"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
SRC="$ROOT/tests/gcc_compat.c"
SHA=$(sha256sum "$SRC" | awk '{print $1}')
pass=0
fail=0
rows=""
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "GCC compatibility tests $TS" | tee -a "$LOG"

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"

    # GCC-compatible option spellings must be accepted.
    flags="-std=c17 -Wall -Wextra -g -O2 -fno-pie -no-pie -static -pipe -pthread"
    if ( cd "$W" && "$CC" $flags -c -o flags.o "$SRC" ) >>"$LOG" 2>&1; then
        ok "$arch: GCC-compatible option spellings"
    else
        bad "$arch: GCC-compatible option spellings rejected"
    fi

    tri=$("$CC" -dumpmachine 2>>"$LOG")
    ver=$("$CC" -dumpversion 2>>"$LOG")
    if [ "$tri" = "${arch}-linux-myos" ] && [ -n "$ver" ]; then
        ok "$arch: -dumpmachine/-dumpversion ($tri $ver)"
    else
        bad "$arch: -dumpmachine/-dumpversion got '$tri' '$ver'"
    fi

    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        bin="$W/gcc_compat-$opt"
        if ! ( cd "$W" && "$CC" $flag -o "$bin" "$SRC" ) >>"$LOG" 2>&1; then
            bad "$arch/$opt: compile/link failed"
            rows="${rows}| $arch | $opt | FAIL(compile) | - |"$'\n'
            continue
        fi
        "$RUN" "$bin" >"$W/out-$opt.txt" 2>"$W/err-$opt.txt"
        rc=$?
        want="ok m=4 n=10 z=2 s=5 g=3 c=2,3,13 later=9 sq=25 r=2 v=3 p=4 id=27 w=8,2 u=66,B br=1"
        if [ "$rc" -eq 0 ] && grep -qF "$want" "$W/out-$opt.txt" &&
           grep -qxF 'gcc ok' "$W/out-$opt.txt"; then
            ok "$arch/$opt: language/optimizer output"
            rows="${rows}| $arch | $opt | PASS | PASS |"$'\n'
        else
            bad "$arch/$opt: rc=$rc output=[$(tr '\n' '|' <"$W/out-$opt.txt")]"
            rows="${rows}| $arch | $opt | FAIL | FAIL |"$'\n'
        fi
    done
done

{
    echo "# GCC 兼容性与优化验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 测试源：\`tests/gcc_compat.c\`"
    echo "- 源码 SHA-256：\`$SHA\`"
    echo "- 覆盖：三目 \`?:\`（算术/指针/副作用）、\`static\`/\`extern\`/"
    echo "  静态局部变量/\`static inline\`、\`register/auto/volatile/const/restrict\`、"
    echo "  结构体/联合初始化列表、结构体赋值、相邻字符串字面量拼接、"
    echo "  \`-O1\` 代数恒等式/常量分支/强度削减、GCC 兼容驱动选项。"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 优化 | 编译链接 | 运行/输出 |"
    echo "|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "每个架构还验证了 \`-std=c17 -Wall -Wextra -g -O2 -fno-pie -no-pie"
    echo "-static -pipe -pthread\` 选项可接受，以及"
    echo "\`-dumpmachine\` / \`-dumpversion\` 输出。"
    echo
    echo "## 示例输出（x86_64, -O1）"
    echo
    echo '```'
    cat "$WORK/x86_64/out-O1.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "完整日志：\`logs/gcc-compat-test.log\`。"
} > docs/GCC_COMPAT.md

echo "GCC compatibility tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
