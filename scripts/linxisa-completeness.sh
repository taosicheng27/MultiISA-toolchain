#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# linxisa-completeness.sh - official LinxISA v0.58 scalar audit.
#
# The linxisa target implements the official v0.58 bit layouts from
#   https://github.com/LinxISA/linx-isa/tree/main/isa/v0.58
# for a documented scalar subset (ALU, memory, comparisons, block-split
# control flow, SETRET/CALL/RET, ACRC system traps and EBREAK).
#
# This script verifies:
#   * every canonical mnemonic appears in the executable test,
#   * official encoding spot checks (independent bit-field formulas),
#   * assembler/decode/execute/disassemble of the full subset,
#   * raw RISC-V opcodes are rejected by the simulator,
#   * unknown mnemonics are rejected by the assembler,
#   * compiler + CRT + libmyc still produce a runnable C program.
set -u
export LC_ALL=C

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
mkdir -p logs docs build/linxisa build/isa
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/linxisa-completeness.log"
: > "$LOG"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
pass=0
fail=0
results=""

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    make -s all >>"$LOG" 2>&1 || { echo "build failed" >&2; exit 1; }
fi

AS="$ROOT/build/bin/linxisa-linux-myos-as"
LD="$ROOT/build/bin/linxisa-linux-myos-ld"
RUN="$ROOT/build/bin/linxisa-linux-myos-run"
OBJDUMP="$ROOT/build/bin/linxisa-linux-myos-objdump"
CC="$ROOT/build/bin/linxisa-linux-myos-cc"
ALL="$ROOT/tests/linxisa/all_insns.s"
PROBE="$ROOT/tests/linxisa/encoding_probe.s"
CANON="$ROOT/build/isa/linxisa_canonical.txt"
CUR="$ROOT/build/isa/linxisa_current.txt"

cat > "$CANON" <<'EOF'
lui addi subi andi ori xori slli srli srai
add sub and or xor sll srl sra mul mulu div divu rem remu
cmp.eq cmp.ne cmp.lt cmp.ge cmp.ltu cmp.geu
cmp.eqi cmp.nei cmp.lti cmp.gei cmp.ltui cmp.geui
setc.eqi setc.nei bstart.std j jal ret
beq bne blt bge bltu bgeu beqz bnez
ldi.u sdi.u lbi lbui sbi sd ld
li acrc
EOF
tr -s '[:space:]' '\n' < "$CANON" | grep -v '^[[:space:]]*#' |
    grep -v '^[[:space:]]*$' | sort -u > "$CANON.tmp"
mv "$CANON.tmp" "$CANON"
canon_count=$(wc -l < "$CANON")

awk '
{
  line=$0
  sub(/\/\/.*/,"",line)
  sub(/;.*/,"",line)
  gsub(/^[ \t]+|[ \t]+$/,"",line)
  if (line=="" || line ~ /^\./ || line ~ /:$/) next
  n=split(line,a,/[ \t]+/)
  m=a[1]
  if (m ~ /^[a-z][a-z0-9.]*$/) print m
}' "$ALL" | sort -u > "$CUR"
cur_count=$(wc -l < "$CUR")
missing=$(comm -23 "$CANON" "$CUR")
extra=$(comm -13 "$CANON" "$CUR")
inv_status=PASS
if [ -n "$missing" ]; then
    inv_status=FAIL
    echo "[inventory] missing from executable test: $(echo $missing)" | tee -a "$LOG"
fi
echo "[inventory] canonical=$canon_count tested=$cur_count extra=$(echo $extra)" |
    tee -a "$LOG"
[ "$inv_status" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| 指令清单 (canonical ${canon_count}) | ${inv_status} | \`tests/linxisa/all_insns.s\` |"$'\n'

# 1. Full executable test
all_ok=FAIL
if "$AS" -o "$ROOT/build/linxisa/all_insns.o" "$ALL" >>"$LOG" 2>&1 &&
   "$LD" -o "$ROOT/build/linxisa/all_insns" "$ROOT/build/linxisa/all_insns.o" >>"$LOG" 2>&1; then
    "$RUN" "$ROOT/build/linxisa/all_insns" >>"$LOG" 2>&1
    rc=$?
    echo "[all_insns] exit=$rc" >>"$LOG"
    [ "$rc" -eq 0 ] && all_ok=PASS
else
    echo "[all_insns] assemble/link failed" >>"$LOG"
fi
[ "$all_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| 全指令执行与结果校验 | ${all_ok} | exit 0 |"$'\n'

# 2. ebreak
eb_ok=FAIL
if "$AS" -o "$ROOT/build/linxisa/ebreak.o" tests/linxisa/ebreak.s >>"$LOG" 2>&1 &&
   "$LD" -o "$ROOT/build/linxisa/ebreak" "$ROOT/build/linxisa/ebreak.o" >>"$LOG" 2>&1; then
    "$RUN" "$ROOT/build/linxisa/ebreak" >>"$LOG" 2>&1
    [ $? -eq 0 ] && eb_ok=PASS
fi
[ "$eb_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| EBREAK 停机语义 | ${eb_ok} | exit 0 |"$'\n'

# 3. Raw RISC-V major opcodes must be rejected (official v0.58 differs).
rej_ok=PASS
rej_detail=""
for word in 00000033 00000013 00000003 00000023 0000002f 00000067 0000006f; do
    src="$ROOT/build/linxisa/rej_$word.s"
    {
        echo ".text"
        echo ".global _start"
        echo "_start:"
        echo "    .word 0x$word"
    } > "$src"
    if "$AS" -o "$src.o" "$src" >>"$LOG" 2>&1 &&
       "$LD" -o "$src.elf" "$src.o" >>"$LOG" 2>&1; then
        "$RUN" "$src.elf" >>"$LOG" 2>&1
        rc=$?
        rej_detail="${rej_detail} 0x${word}:${rc}"
        [ "$rc" -eq 125 ] || rej_ok=FAIL
    else
        rej_ok=FAIL
        rej_detail="${rej_detail} 0x${word}:build-fail"
    fi
done
echo "[reject] RISC-V opcodes (expect 125):$rej_detail" | tee -a "$LOG"
[ "$rej_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| RISC-V opcode 拒绝 | ${rej_ok} | 0x33/13/03/23/2F/67/6F -> 125 |"$'\n'

# 4. Unknown mnemonic must be rejected by the assembler
bad_ok=PASS
if "$AS" -o "$ROOT/build/linxisa/bad.o" tests/linxisa/bad_mnemonic.s >>"$LOG" 2>&1; then
    bad_ok=FAIL
fi
[ "$bad_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| 未知助记符拒绝 | ${bad_ok} | assembler nonzero |"$'\n'

# 5. Disassembler must decode every instruction in all_insns.s
dis_ok=FAIL
if "$AS" -o "$ROOT/build/linxisa/dis.o" "$ALL" >>"$LOG" 2>&1; then
    words=$("$OBJDUMP" "$ROOT/build/linxisa/dis.o" 2>>"$LOG" | grep -c '\.word' || true)
    echo "[disasm] unknown .word lines=$words" >>"$LOG"
    [ "$words" -eq 0 ] && dis_ok=PASS
fi
[ "$dis_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| 反汇编完整译码 | ${dis_ok} | 0 unknown .word |"$'\n'

# 6. Official encoding spot checks (independent field formulas).
enc_ok=FAIL
if "$AS" -o "$ROOT/build/linxisa/probe.o" "$PROBE" >>"$LOG" 2>&1; then
    if python3 - "$ROOT/build/linxisa/probe.o" >>"$LOG" 2>&1 <<'PY'
import struct, sys
d = open(sys.argv[1], 'rb').read()
h = struct.unpack_from('<16sHHIQQQIHHHHHH', d, 0)
shoff, shentsize, shnum, shstrndx = h[6], h[11], h[12], h[13]
shs = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + i * shentsize)
       for i in range(shnum)]
so, ss = shs[shstrndx][4], shs[shstrndx][5]
shstr = d[so:so+ss]
words = []
for sh in shs:
    name = shstr[sh[0]:].split(b'\0', 1)[0]
    if name == b'.text':
        words = [struct.unpack_from('<I', d, sh[4] + 4*i)[0]
                 for i in range(sh[5] // 4)]
# formulas from opcodes/lx_32.opc + encoding/fields.json
def R(op,f,rd,ls,rs,rt,sh=0):
    return (sh&31)<<27 | (rt&3)<<25 | (rs&31)<<20 | (ls&31)<<15 | \
           (f&7)<<12 | (rd&31)<<7 | op
def I(op,f,rd,ls,imm):
    return (imm&0xfff)<<20 | (ls&31)<<15 | (f&7)<<12 | (rd&31)<<7 | op
exp = [
    R(0x05,0,4,2,3,3),          # add a0,a1,->a2 (a2 is Reg5 code 4)
    I(0x15,0,4,2,1),            # addi a0,1,->a2
    I(0x35,0,4,2,1),            # addiw a0,1,->a2
    I(0x29,3,4,1,0),            # ldi.u [sp,0],->a2
    ((4&31)<<15)|((1&31)<<20)|(7<<12)|0x59,  # sdi.u a2,[sp,0]
    (1<<20)|0x302B,             # acrc 1
    0x10102B,                   # ebreak 0
]
for i,(a,b) in enumerate(zip(words,exp)):
    if a != b:
        print(f"encoding mismatch #{i}: got 0x{a:08x} want 0x{b:08x}")
        sys.exit(1)
print("encoding spot checks OK:", " ".join(f"0x{x:08x}" for x in words[:7]))
PY
    then
        enc_ok=PASS
    fi
fi
[ "$enc_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| 官方编码抽查 | ${enc_ok} | ALU/ADDI/ADDIW/LDI.U/SDI.U/ACRC/EBREAK |"$'\n'

# 7. Compiler + CRT + libmyc end-to-end
cc_ok=FAIL
W="$ROOT/build/linxisa/cc"
rm -rf "$W"; mkdir -p "$W"
if ( cd "$W" && "$CC" -o myapp "$ROOT/tests/myapp.c" ) >>"$LOG" 2>&1; then
    out=$( cd "$W" && "$RUN" myapp 2>>"$LOG" )
    rc=$?
    expected="Hello from multiisa toolchain!
math ok"
    [ "$out" = "$expected" ] && [ "$rc" -eq 0 ] && cc_ok=PASS
fi
[ "$cc_ok" = PASS ] && pass=$((pass + 1)) || fail=$((fail + 1))
results="${results}| C 编译/CRT/运行闭环 | ${cc_ok} | myapp exit 0 |"$'\n'

{
    echo "# LinxISA v0.58 官方编码实现审计"
    echo
    echo "- 生成时间：$TS"
    echo "- 官方来源：\`https://github.com/LinxISA/linx-isa/tree/main/isa/v0.58\`"
    echo "- 规范文件：\`opcodes/lx_32.opc\`、\`encoding/fields.json\`、"
    echo "  \`registers/gpr_reg5.json\`、\`semantics_conventions.json\`"
    echo "- 实现范围：官方 **32 位标量**子集（ALU/立即数/乘除余/比较、"
    echo "  字节/字/双字访存、BSTART.STD 控制流、SETRET/CALL/RET、"
    echo "  ACRC 系统调用、EBREAK）。块/命令/Tile/48/64 位格式与 16 位 C"
    echo "  扩展**不在本教学实现范围内**。"
    echo
    echo "## 结果"
    echo
    echo "| 检查项 | 结果 | 说明 |"
    echo "|---|---|---|"
    printf '%s' "$results"
    echo
    echo "canonical 助记符：**${canon_count}**（含汇编伪指令，最终均编码为官方 v0.58 指令）；测试文件覆盖：**${cur_count}**。"
    echo
    echo "日志：\`logs/linxisa-completeness.log\`；编码抽查对象："
    echo "\`tests/linxisa/encoding_probe.s\`；执行覆盖："
    echo "\`tests/linxisa/all_insns.s\`。"
} > docs/LINXISA_COMPLETENESS.md

echo "linxisa official audit: $pass passed, $fail failed" | tee -a "$LOG"
[ "$fail" -eq 0 ]
