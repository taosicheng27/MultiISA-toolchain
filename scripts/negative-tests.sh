#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# negative-tests.sh - error-path tests for the assembler and linker.
#
# A correct toolchain must fail loudly on malformed input.  This script
# generates small bad inputs per architecture and asserts:
#   * the assembler rejects invalid registers,
#   * the assembler rejects out-of-range immediates,
#   * the linker rejects branch displacements that do not fit the field,
#   * the linker rejects undefined symbols.
#
# Each case is written under build/negative/ so the exact input is kept
# for inspection.  The script exits non-zero if any expected failure is
# not observed.
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/negative
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/negative-tests.log"
: > "$LOG"
W="$ROOT/build/negative"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')

pass=0
fail=0

# run_case NAME EXPECT ARCH SOURCE
#   EXPECT = as-reject | ld-reject
run_case() {
    name=$1 expect=$2 arch=$3 src=$4
    s="$W/${arch}_${name}.s"
    o="$W/${arch}_${name}.o"
    e="$W/${arch}_${name}.elf"
    printf '%s\n' "$src" > "$s"
    as="$BINDIR/${arch}-linux-myos-as"
    ld="$BINDIR/${arch}-linux-myos-ld"
    "$as" -o "$o" "$s" >>"$LOG" 2>&1
    arc=$?
    lrc=0
    if [ "$expect" = ld-reject ]; then
        if [ "$arc" -ne 0 ]; then
            echo "[FAIL] $arch/$name: assembly unexpectedly failed (rc=$arc)" | tee -a "$LOG"
            fail=$((fail + 1))
            return
        fi
        "$ld" -o "$e" "$o" >>"$LOG" 2>&1
        lrc=$?
        if [ "$lrc" -ne 0 ]; then
            pass=$((pass + 1))
            echo "[PASS] $arch/$name: linker rejected (rc=$lrc)" >>"$LOG"
        else
            fail=$((fail + 1))
            echo "[FAIL] $arch/$name: linker accepted invalid input" | tee -a "$LOG"
        fi
    else
        if [ "$arc" -ne 0 ]; then
            pass=$((pass + 1))
            echo "[PASS] $arch/$name: assembler rejected (rc=$arc)" >>"$LOG"
        else
            fail=$((fail + 1))
            echo "[FAIL] $arch/$name: assembler accepted invalid input" | tee -a "$LOG"
        fi
    fi
}

echo "negative toolchain tests $TS" | tee -a "$LOG"

# ---- invalid registers ----------------------------------------------
run_case bad_reg as-reject x86_64 \
'.text
.global _start
_start:
  mov %rax, %r99'
run_case bad_reg as-reject aarch64 \
'.text
.global _start
_start:
  add x0, x0, x99'
run_case bad_reg as-reject riscv64 \
'.text
.global _start
_start:
  add a0, a0, a99'
run_case bad_reg as-reject loongarch64 \
'.text
.global _start
_start:
  add.d $a0, $a0, $a99'
run_case bad_reg as-reject linxisa \
'.text
.global _start
_start:
  add a0, a0, ->a99'

# ---- out-of-range immediates ----------------------------------------
run_case imm_range as-reject aarch64 \
'.text
.global _start
_start:
  add x0, x0, #5000'
run_case imm_range as-reject riscv64 \
'.text
.global _start
_start:
  addi a0, a0, 5000'
run_case imm_range as-reject loongarch64 \
'.text
.global _start
_start:
  addi.d $a0, $a0, 5000'
run_case imm_range as-reject linxisa \
'.text
.global _start
_start:
  addi a0, 5000, ->a0'

# ---- shift amount overflow ------------------------------------------
run_case shift_range as-reject riscv64 \
'.text
.global _start
_start:
  slli a0, a0, 64'
run_case shift_range as-reject linxisa \
'.text
.global _start
_start:
  slli a0, 64, ->a0'

# ---- branch displacement overflow -----------------------------------
# x86-64 branches are rel32 and cannot overflow a 64 MiB image, so it is
# intentionally not listed here.
run_case branch_range ld-reject aarch64 \
'.text
.global _start
_start:
  cbz x0, far
  .space 2000000
far:
  nop'
run_case branch_range ld-reject riscv64 \
'.text
.global _start
_start:
  beq a0, a0, far
  .space 8000
far:
  nop'
run_case branch_range ld-reject loongarch64 \
'.text
.global _start
_start:
  beq $a0, $zero, far
  .space 200000
far:
  nop'
run_case branch_range ld-reject linxisa \
'.text
.global _start
_start:
  beq a0, a0, far
  .space 200000
far:
  nop'

# ---- undefined symbols ----------------------------------------------
for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    run_case undef_sym ld-reject "$arch" \
'.text
.global _start
_start:
  nop
.data
.quad missing_symbol'
done

echo "negative tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
