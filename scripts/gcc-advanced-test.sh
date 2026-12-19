#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# gcc-advanced-test.sh - advanced GCC/C feature coverage.
#
# Compiles two sources for all five ISAs at -O0/-O1:
#
#   tests/gcc_advanced.c:
#     * function pointers (local, parameter, global, struct-returning),
#     * struct/union by-value parameters and aggregate returns,
#     * designated initializers (.field=, [index]=),
#     * compound literals (Type){...},
#     * general variadic functions defined with stdarg.h (not just printf).
#
#   tests/gcc_float.c:
#     * scalar double/float add/sub/mul/div, unary minus, comparisons,
#     * int<->double conversions, %f / %.Nf printf formatting (soft-float).
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/adv docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/gcc-advanced-test.log"
: > "$LOG"
WORK="$ROOT/build/adv"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
pass=0
fail=0
rows=""
ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "GCC advanced-feature tests $TS" | tee -a "$LOG"

# run_one <arch> <opt> <test-stem> <src> <expected-last-line>
run_one() {
    local arch="$1" opt="$2" stem="$3" src="$4" want="$5"
    local CC="$BINDIR/${arch}-linux-myos-cc"
    local RUN="$BINDIR/${arch}-linux-myos-run"
    local flag="" bin="$WORK/${stem}-${arch}-${opt}"
    [ "$opt" = O1 ] && flag="-O1"
    if ! ( cd "$WORK" && "$CC" $flag -o "$bin" "$src" ) >>"$LOG" 2>&1; then
        bad "$arch/$opt/$stem: compile/link failed"
        rows="${rows}| $arch | $opt | $stem | FAIL(compile) | - |"$'\n'
        return
    fi
    "$RUN" "$bin" >"$WORK/out-${stem}-${arch}-${opt}.txt" 2>>"$LOG"
    local rc=$?
    if [ "$rc" -eq 0 ] && grep -qxF "$want" "$WORK/out-${stem}-${arch}-${opt}.txt"; then
        ok "$arch/$opt/$stem: output"
        rows="${rows}| $arch | $opt | $stem | PASS | PASS |"$'\n'
    else
        bad "$arch/$opt/$stem: rc=$rc out=[$(tr '\n' '|' <"$WORK/out-${stem}-${arch}-${opt}.txt")]"
        rows="${rows}| $arch | $opt | $stem | FAIL | FAIL |"$'\n'
    fi
}

ADV_SRC="$ROOT/tests/gcc_advanced.c"
FLT_SRC="$ROOT/tests/gcc_float.c"
ADV_SHA=$(sha256sum "$ADV_SRC" | awk '{print $1}')
FLT_SHA=$(sha256sum "$FLT_SRC" | awk '{print $1}')

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    for opt in O0 O1; do
        run_one "$arch" "$opt" advanced "$ADV_SRC" "advanced ok"
        run_one "$arch" "$opt" float "$FLT_SRC" "float ok"
    done
done

{
    echo "# GCC 高级特性与浮点验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 测试源：\`tests/gcc_advanced.c\` (SHA-256 \`$ADV_SHA\`)"
    echo "- 测试源：\`tests/gcc_float.c\` (SHA-256 \`$FLT_SHA\`)"
    echo
    echo "## 覆盖范围"
    echo
    echo "- **函数指针**：局部变量、函数参数、全局变量、返回结构体的函数指针，"
    echo "  以及结构体上条件表达式选择函数指针的间接调用。"
    echo "- **结构体/联合按值传参/返回**：多槽 (\`ceil(size/8)\`) 参数传递、"
    echo "  隐藏 sret 指针返回聚合值、聚合赋值/初始化/返回使用字节拷贝。"
    echo "- **指定位初始化器与复合字面量**：\`.field =\` / \`[index] =\`（含稀疏数组），"
    echo "  以及 \`(Type){...}\` 复合字面量生成的隐藏临时量。"
    echo "- **通用可变参数函数**：\`stdarg.h\`（\`va_list/va_start/va_arg/va_end\`），"
    echo "  变参倒序压栈 + 定参后压，支持 \`int\` 等标量变参（不止 \`printf\`）。"
    echo "- **标量浮点（软浮点子集）**：\`double\`/\`float\` 以 64 位 IEEE-754 位模式"
    echo "  存放于整数寄存器，\`lib/softfloat.c\` 实现加/减/乘/除、取负、比较、"
    echo "  \`int\`↔\`double\` 转换与 \`%f\`/\`%.Nf\` 格式化。"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 优化 | 测试 | 编译链接 | 运行/输出 |"
    echo "|---|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "## 示例输出（x86_64, -O1）"
    echo
    echo '### gcc_advanced.c'
    echo '```'
    cat "$WORK/out-advanced-x86_64-O1.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo '### gcc_float.c'
    echo '```'
    cat "$WORK/out-float-x86_64-O1.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "## 限制"
    echo
    echo "- 浮点为教学级软浮点：无 \`long double\`、无 IEEE 舍入模式控制、"
    echo "  \`float\` 按 \`double\` 计算后截断；硬浮点、FPU 寄存器约定、"
    echo "  以及 **向量/SIMD 扩展** 均不在本子集内。"
    echo
    echo "完整日志：\`logs/gcc-advanced-test.log\`。"
} > docs/GCC_ADVANCED.md

echo "GCC advanced-feature tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
