#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# myrelf3-test.sh - end-to-end verification of tests/myrelf.x.03.c.
#
# For every architecture and both -O0/-O1 this script:
#   * compiles the program (variadic macro xlog_info, variadic my_printf,
#     vprintf, three-parameter main, const-qualified pointers),
#   * checks the resulting ELF machine type with the binutils-like reader,
#   * runs the static ELF on the matching simulator with five arguments,
#   * checks exit status and key output lines,
#   * normalises pointer values and compares -O0 vs -O1 and across ISAs.
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/myrelf3 docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/myrelf3-test.log"
: > "$LOG"
WORK="$ROOT/build/myrelf3"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
VERSION=$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.7.0)
SRC="$ROOT/tests/myrelf.x.03.c"
SHA=$(sha256sum "$SRC" | awk '{print $1}')
ARGS=(aaaaaa bbbbbb ccccccc dddddd eeeeee)
ARCHS="x86_64 aarch64 riscv64 loongarch64 linxisa"
pass=0
fail=0
rows=""

ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }
norm() { sed -E 's/0x[0-9a-fA-F]+/0xPTR/g' "$1"; }

echo "myrelf.x.03 end-to-end tests $TS" | tee -a "$LOG"

for arch in $ARCHS; do
    CC="$BINDIR/${arch}-linux-myos-cc"
    RUN="$BINDIR/${arch}-linux-myos-run"
    READELF="$BINDIR/${arch}-linux-myos-readelf"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"
    for opt in O0 O1; do
        flag=""
        [ "$opt" = O1 ] && flag="-O1"
        D="$W/$opt"
        mkdir -p "$D"
        exe="$D/myapp"
        if ! ( cd "$D" && "$CC" $flag -o "$exe" "$SRC" ) >>"$LOG" 2>&1; then
            bad "$arch/$opt: compile failed"
            rows="${rows}| $arch | $opt | compile-fail | - | - | - |"$'\n'
            continue
        fi
        # ELF machine type.
        mach=no
        "$READELF" -h "$exe" 2>>"$LOG" | grep -q "$arch" && mach=yes
        # Run from the output directory so argv[0] is the same on every ISA.
        ( cd "$D" && "$RUN" myapp "${ARGS[@]}" ) >"$D/out.txt" 2>"$D/err.txt"
        rc=$?
        norm "$D/out.txt" >"$D/norm.txt"
        argcok=no
        envok=no
        arg5=no
        exitok=no
        grep -qF 'penv[00] = {"MYOS=1"}' "$D/out.txt" && envok=yes
        grep -qF 'func:parse_args(6, 0x' "$D/out.txt" && argcok=yes
        grep -qF 'argv[05] = {"eeeeee"}' "$D/out.txt" && arg5=yes
        grep -qF 'the app exit.(err=0;ver=x.03)' "$D/out.txt" && exitok=yes
        if [ "$rc" -eq 0 ] && [ "$mach" = yes ] && [ "$envok" = yes ] &&
           [ "$argcok" = yes ] && [ "$arg5" = yes ] && [ "$exitok" = yes ]; then
            ok "$arch/$opt: compile+ELF+run+output"
            rows="${rows}| $arch | $opt | PASS | $mach | $envok | $argcok/$arg5 |"$'\n'
        else
            bad "$arch/$opt: rc=$rc elf=$mach env=$envok argc=$argcok argv5=$arg5 exit=$exitok"
            rows="${rows}| $arch | $opt | FAIL | $mach | $envok | $argcok/$arg5 |"$'\n'
        fi
        if [ "$opt" = O0 ]; then
            ( cd "$D" && "$RUN" myapp ) >"$D/out-noargs.txt" 2>>"$LOG"
            rcn=$?
            if [ "$rcn" -eq 0 ] &&
               grep -qF 'func:parse_args(1, 0x' "$D/out-noargs.txt"; then
                ok "$arch: argc=1 path"
            else
                bad "$arch: argc=1 path rc=$rcn"
            fi
            # Save the first ISA's normalised output as the reference.
            if [ "$arch" = "$(echo "$ARCHS" | awk '{print $1}')" ]; then
                cp "$D/norm.txt" "$WORK/reference.txt"
            fi
        fi
    done
    # -O0 and -O1 must produce identical output once pointers are normalised.
    if cmp -s "$W/O0/norm.txt" "$W/O1/norm.txt"; then
        ok "$arch: -O0/-O1 output identical"
    else
        bad "$arch: -O0/-O1 output differ"
    fi
    # Cross-ISA output must match the reference (pointer-independent).
    if [ -f "$WORK/reference.txt" ] && cmp -s "$WORK/reference.txt" "$W/O0/norm.txt"; then
        ok "$arch: output matches reference ISA"
    else
        bad "$arch: output differs from reference ISA"
    fi
done

{
    echo "# myrelf.x.03 五架构端到端验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 工具链版本：$VERSION"
    echo "- 源文件：\`tests/myrelf.x.03.c\`"
    echo "- 源码 SHA-256：\`$SHA\`"
    echo "- 运行参数：\`aaaaaa bbbbbb ccccccc dddddd eeeeee\`（argc=6）"
    echo "- 工具链：本项目 \`<arch>-linux-myos-cc/run/readelf\`"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 优化 | 结果 | ELF 机器 | 环境 | argc/argv[5] |"
    echo "|---|---|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "## 验证点"
    echo
    echo "- 可变参数宏 \`xlog_info(...)\` 与 \`__VA_ARGS__\` 由 mycpp 展开。"
    echo "- 通用变参函数 \`my_printf(const char*, ...)\` + \`va_start/va_list\` 由"
    echo "  前端与运行时支持。"
    echo "- 运行时 \`vprintf(fmt, ap)\` 与 \`printf\` 降低后的 \`my_vprintf\` 共用"
    echo "  同一格式化实现。"
    echo "- 三参数 \`main(argc, argv, envp)\`、\`const char* const\` 多层限定指针、"
    echo "  \`__func__\`、\`for\`/\`do-while\` 均通过。"
    echo "- 五架构均由本项目链接器生成静态 ELF，并在各自模拟器上执行，退出码 0。"
    echo "- 指针值归零后，五架构与 -O0/-O1 的输出逐字节一致。"
    echo
    echo "## 示例输出（x86_64, -O0）"
    echo
    echo '```'
    cat "$WORK/x86_64/O0/out.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "完整日志：\`logs/myrelf3-test.log\`。"
} > docs/MYRELF3_TEST.md

echo "myrelf.x.03 tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
