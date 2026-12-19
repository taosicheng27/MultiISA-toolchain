#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# myrelf4-test.sh - end-to-end verification of tests/myrelf.x.04.c.
#
# The program exercises block-scoped loop variables, octal/ESC escapes,
# the extended ctype predicates, hexdump-style pointer reads and the
# variadic log helper.  For every architecture and -O0/-O1 it compiles,
# checks the ELF machine, runs on the simulator and compares the full
# output (byte-identical across -O0/-O1 and across all five ISAs).
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/myrelf4 docs
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/myrelf4-test.log"
: > "$LOG"
WORK="$ROOT/build/myrelf4"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
VERSION=$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.7.0)
SRC="$ROOT/tests/myrelf.x.04.c"
SHA=$(sha256sum "$SRC" | awk '{print $1}')
ARGS=(aaaaaa bbbbbb ccccccc dddddd eeeeee)
ARCHS="x86_64 aarch64 riscv64 loongarch64 linxisa"
REF_ARCH="x86_64"
pass=0
fail=0
rows=""

ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "myrelf.x.04 end-to-end tests $TS" | tee -a "$LOG"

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
            rows="${rows}| $arch | $opt | compile-fail | - | - |"$'\n'
            continue
        fi
        mach=no
        "$READELF" -h "$exe" 2>>"$LOG" | grep -q "$arch" && mach=yes
        ( cd "$D" && "$RUN" myapp "${ARGS[@]}" ) >"$D/out.txt" 2>"$D/err.txt"
        rc=$?
        hex0=no; hex1=no; hex2=no; exitok=no; esc=no; env=no; lines=0
        grep -qF 'func:xhexdump0' "$D/out.txt" && hex0=yes
        grep -qF 'func:xhexdump1' "$D/out.txt" && hex1=yes
        grep -qF 'func:xhexdump2' "$D/out.txt" && hex2=yes
        grep -qF 'the app exit.(err=0;ver=x.04)' "$D/out.txt" && exitok=yes
        grep -qF 'MYOS=1' "$D/out.txt" && env=yes
        grep -q $'\033' "$D/out.txt" && esc=yes
        lines=$(wc -l < "$D/out.txt")
        if [ "$rc" -eq 0 ] && [ "$mach" = yes ] && [ "$hex0" = yes ] &&
           [ "$hex1" = yes ] && [ "$hex2" = yes ] && [ "$exitok" = yes ] &&
           [ "$env" = yes ] && [ "$esc" = yes ] && [ "$lines" -gt 100 ]; then
            ok "$arch/$opt: compile+ELF+run+output ($lines lines)"
            rows="${rows}| $arch | $opt | PASS | $mach | $hex0/$hex1/$hex2 | $lines |"$'\n'
        else
            bad "$arch/$opt: rc=$rc elf=$mach hex=$hex0/$hex1/$hex2 env=$env esc=$esc exit=$exitok lines=$lines"
            rows="${rows}| $arch | $opt | FAIL | $mach | $hex0/$hex1/$hex2 | $lines |"$'\n'
        fi
        if [ "$opt" = O0 ] && [ "$arch" = "$REF_ARCH" ]; then
            cp "$D/out.txt" "$WORK/reference.txt"
        fi
    done
    if cmp -s "$W/O0/out.txt" "$W/O1/out.txt"; then
        ok "$arch: -O0/-O1 output identical"
    else
        bad "$arch: -O0/-O1 output differ"
    fi
    if [ -f "$WORK/reference.txt" ] && cmp -s "$WORK/reference.txt" "$W/O0/out.txt"; then
        ok "$arch: output matches reference ISA"
    else
        bad "$arch: output differs from reference ISA"
    fi
done

{
    echo "# myrelf.x.04 五架构端到端验证报告"
    echo
    echo "- 生成时间：$TS"
    echo "- 工具链版本：$VERSION"
    echo "- 源文件：\`tests/myrelf.x.04.c\`"
    echo "- 源码 SHA-256：\`$SHA\`"
    echo "- 运行参数：\`aaaaaa bbbbbb ccccccc dddddd eeeeee\`"
    echo "- 工具链：本项目 \`<arch>-linux-myos-cc/run/readelf\`"
    echo
    echo "## 结果"
    echo
    echo "| 架构 | 优化 | 结果 | ELF 机器 | xhexdump0/1/2 | 输出行数 |"
    echo "|---|---|---|---|---|---|"
    printf '%s' "$rows"
    echo
    echo "## 验证点"
    echo
    echo "- 块作用域：同一函数内多个兄弟 \`for (int j = ...)\` 拥有独立作用域。"
    echo "- 字符串转义：八进制、\`\\a \\b \\f \\v \\e\` 正确编码。"
    echo "- 扩展 ctype：\`ispunct/isblank/iscntrl/isgraph/isprint\`。"
    echo "- 模拟器初始栈在保护页下保留 4 KiB 映射余量，兼容 hexdump 式邻近栈区读取。"
    echo "- 五架构、-O0/-O1 输出逐字节一致。"
    echo
    echo "## 示例输出（x86_64, -O0，前 12 行）"
    echo
    echo '```'
    head -12 "$WORK/$REF_ARCH/O0/out.txt" 2>/dev/null || echo "(missing)"
    echo '```'
    echo
    echo "完整日志：\`logs/myrelf4-test.log\`。"
} > docs/MYRELF4_TEST.md

echo "myrelf.x.04 tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
