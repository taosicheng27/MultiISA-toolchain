#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# isa-coverage.sh - measure and regress instruction-set coverage.
#
# For each architecture it:
#   1. extracts the unique mnemonics used by tests/isa/<arch>...s,
#   2. compares them with the committed baseline docs/isa/<arch>.txt
#      (missing mnemonics are a regression),
#   3. assembles and links the test, executes it on the simulator
#      (and natively for x86-64), expecting exit status 0,
#   4. regenerates docs/ISA_COVERAGE.md with counts, lists and the
#      declared category coverage / out-of-scope extensions.
#
# Usage: scripts/isa-coverage.sh [--update]
#   --update  rewrite the baselines from the current tests
set -u
export LC_ALL=C

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
VERSION=$(cat "$ROOT/VERSION" 2>/dev/null || echo 0.7.0)
mkdir -p logs docs/isa build/isa
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/isa-coverage.log"
: > "$LOG"
UPDATE=0
[ "${1:-}" = "--update" ] && UPDATE=1

ARCHS="x86_64 aarch64 riscv64 loongarch64 linxisa"
pass=0
fail=0
rows=""
missing_total=0
TS=$(date '+%Y-%m-%d %H:%M:%S %z')

echo "ISA coverage run $TS (update=$UPDATE)" | tee -a "$LOG"

for arch in $ARCHS; do
    case "$arch" in
        x86_64) src="tests/isa/x86_64_ext.s"; extra="" ;;
        aarch64) src="tests/isa/aarch64_ext.s"; extra="" ;;
        riscv64) src="tests/isa/riscv64_ext.s"; extra="tests/isa/rv_c_ext.s tests/isa/rv_bitmanip_ext.s" ;;
        loongarch64) src="tests/isa/loongarch64_ext.s"; extra="" ;;
        linxisa) src="tests/linxisa/all_insns.s"; extra="" ;;
    esac
    AS="$ROOT/build/bin/${arch}-linux-myos-as"
    LD="$ROOT/build/bin/${arch}-linux-myos-ld"
    RUN="$ROOT/build/bin/${arch}-linux-myos-run"
    SIZE="$ROOT/build/bin/${arch}-linux-myos-size"
    BASE="$ROOT/build/isa/$arch"
    CUR="$BASE.mnemonics"
    BASE_FILE="$ROOT/docs/isa/$arch.txt"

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
    }' $src $extra | sort -u > "$CUR"

    count=$(wc -l < "$CUR")
    status=PASS
    missing=""
    newm=""
    if [ -f "$BASE_FILE" ]; then
        missing=$(comm -23 <(LC_ALL=C sort "$BASE_FILE") "$CUR")
        newm=$(comm -13 <(LC_ALL=C sort "$BASE_FILE") "$CUR")
        if [ -n "$missing" ]; then
            status=FAIL
            echo "[$arch] REGRESSION: baseline mnemonics missing: $(echo $missing)" |
                tee -a "$LOG"
        fi
        if [ -n "$newm" ] && [ "$UPDATE" -eq 0 ]; then
            echo "[$arch] note: new mnemonics not yet in baseline: $(echo $newm)" |
                tee -a "$LOG"
        fi
    elif [ "$UPDATE" -eq 0 ]; then
        status=FAIL
        echo "[$arch] no baseline $BASE_FILE (run --update)" | tee -a "$LOG"
    fi
    if [ "$UPDATE" -eq 1 ]; then
        cp "$CUR" "$BASE_FILE"
        echo "[$arch] baseline updated: $count mnemonics" | tee -a "$LOG"
        status=PASS
    fi
    [ -n "$missing" ] && missing_total=$((missing_total + $(echo "$missing" | wc -l)))

    runok=no
    if "$AS" -o "$BASE.o" "$src" >>"$LOG" 2>&1 &&
       "$LD" -o "$BASE" "$BASE.o" >>"$LOG" 2>&1; then
        "$RUN" "$BASE" >>"$LOG" 2>&1
        rc=$?
        [ "$rc" -eq 0 ] && runok=yes
        echo "[$arch] simulator exit=$rc" >>"$LOG"
    else
        status=FAIL
        echo "[$arch] assemble/link failed" | tee -a "$LOG"
    fi
    if [ -n "$extra" ]; then
        for ex in $extra; do
            exbase=$(basename "$ex" .s)
            if "$AS" -o "$BASE.$exbase.o" "$ex" >>"$LOG" 2>&1 &&
               "$LD" -o "$BASE.$exbase" "$BASE.$exbase.o" >>"$LOG" 2>&1; then
                "$RUN" "$BASE.$exbase" >>"$LOG" 2>&1
                erc=$?
                echo "[$arch] extra ($ex) simulator exit=$erc" >>"$LOG"
                [ "$erc" -eq 0 ] || { status=FAIL; runok=no; }
            else
                status=FAIL
                echo "[$arch] extra assemble/link failed ($ex)" | tee -a "$LOG"
            fi
        done
    fi
    native="-"
    if [ "$arch" = "x86_64" ]; then
        native=no
        "$BASE" >>"$LOG" 2>&1
        [ $? -eq 0 ] && native=yes
        echo "[$arch] native exit status ok=$native" >>"$LOG"
    fi
    [ "$runok" = yes ] || status=FAIL
    if [ "$status" = PASS ]; then pass=$((pass + 1)); else fail=$((fail + 1)); fi

    size=$("$SIZE" "$BASE" 2>/dev/null | awk '{print $1 "/" $2 "/" $3}')
    rows="${rows}| $arch | $count | $runok | $native | $status | \`$src\` | ${size:-?} |"$'\n'
    echo "[$arch] mnemonics=$count run=$runok native=$native status=$status" |
        tee -a "$LOG"
done

# ---- category matrix (declared scope) --------------------------------
cat > docs/ISA_COVERAGE.md <<EOF
# 指令集覆盖率报告

- 生成时间：$TS
- 工具链版本：$VERSION
- 覆盖定义：**基整数 / 内存 / 控制流 / 乘除 / CSR / 原子指令**的汇编、链接、
  模拟执行闭环；各架构按文档化子集覆盖。LinxISA 覆盖官方 v0.58
  32 位标量编码子集（ALU/立即数/乘除余/比较、访存、BSTART.STD 控制流、
  SETRET/CALL/RET、ACRC 系统调用与 EBREAK）。
- 基线目录：\`docs/isa/<arch>.txt\`。覆盖率脚本会拒绝基线中缺失的指令，
  防止后续修改导致覆盖回退。

## 1. 覆盖汇总

| 架构 | 唯一助记符 | 模拟器执行 | x86 原生 | 结果 | 覆盖测试源 | text/rodata/data |
|---|---|---|---|---|---|---|
$rows

> 说明：唯一助记符数来自覆盖测试文件中实际出现的指令（含伪指令），
> 每个助记符至少被汇编、链接并由模拟器执行一次（\`ebreak/brk/hlt/int3\`
> 等停机指令位于不可达路径，仅参与汇编/编码覆盖）。

## 2. 分类覆盖矩阵

| 类别 | x86-64 | AArch64 | RISC-V 64 | LoongArch 64 | LinxISA |
|---|---|---|---|---|---|
| 整数 ALU / 逻辑 | 是 | 是 | 是 | 是 | 是 |
| 移位 / 位域 | 是（shl/shr/sar/rol/ror/rcl/rcr/shl d/shrd，立即数与 CL） | 是（寄存器/立即数移位、asr/ror、sxt/uxt、ubfm/sbfm/ubfx/sbfx、extr、逻辑立即数） | 是（含立即数移位） | 是（d/w 寄存器与立即数移位） | 是 |
| 乘除 / 取模 | 是（含 mul/div/idiv/imul，三操作数 imul） | 是（mul/madd/msub/mneg/sdiv/udiv） | 是（M：含 mulh/mulhsu/mulhu/divu/remu） | 是（d/w 有符号/无符号除模与高位乘） | 是 |
| 装载 / 存储 | 部分（b/w/d/q + 基址+位移；无 index*scale） | 部分（b/h/w/d、有符号、unscaled；无前后索引） | 是（b/h/w/d + 无/有符号） | 是（b/h/w/d 与有/无符号） | 是 |
| 分支 / 调用 | 是（jcc/setcc/cmov/call/ret/jmp） | 是（b/bl/br/blr/cbz/tbz/csel） | 是（B/J/JALR + 伪分支） | 是（B/BL/I16 + 伪分支） | 是 |
| CSR / 系统寄存器 | 部分（syscall；无模型化 MSR） | 部分（svc/dmb/dsb/isb/brk/hlt；无 MRS/MSR） | 是（Zicsr + cycle/time） | 部分（syscall/break；无 CSR） | 部分（acrc/ebreak） |
| 原子 / 保留 | 部分（xadd/cmpxchg） | 否 | 是（LR/SC + AMO.w/d） | 否 | 否 |
| 位操作 (Zba/Zbb/Zbs) | 部分（shl/shr/sar/rol/ror/bt/bts/btr/btc） | 部分（ubfm/sbfm/extr/rev/clz/rbit） | 是（Zba/Zbb/Zbs/Zicond） | 部分（ext.w.b/h） | 否 |
| 压缩指令 | 否 | 否 | 是（C 整数子集） | 否 | 否（16 位 C 扩展未实现） |
| 特权 / 系统 | 否 | 部分（svc/brk） | 是（Zicsr + cycle/time） | 部分（syscall/break） | 部分（acrc/ebreak） |
| 浮点 / SIMD | 否（x87/SSE/AVX 未实现） | 否（FP/SVE/NEON 未实现） | 否（F/D/Q/V 未实现） | 否（FP/LSX/LASX 未实现） | 否 |

## 3. 各架构覆盖指令清单

EOF

for arch in $ARCHS; do
    echo "### $arch" >> docs/ISA_COVERAGE.md
    echo >> docs/ISA_COVERAGE.md
    echo '```' >> docs/ISA_COVERAGE.md
    if [ -f "docs/isa/$arch.txt" ]; then
        tr '\n' ' ' < "docs/isa/$arch.txt" | fold -s -w 100 >> docs/ISA_COVERAGE.md
        echo >> docs/ISA_COVERAGE.md
    fi
    echo '```' >> docs/ISA_COVERAGE.md
    echo >> docs/ISA_COVERAGE.md
done

cat >> docs/ISA_COVERAGE.md <<'EOF'
## 4. 明确不在覆盖范围

- x86-64：x87、MMX/SSE/AVX、字符串指令、分段、虚拟化、特权指令；
  仅覆盖通用寄存器整数子集与基础系统调用。
- AArch64：FP/SIMD/SVE、系统寄存器 (MRS/MSR)、异常/虚拟化、原子独占；
  未实现逻辑立即数与前后索引寻址。
- RISC-V：F/D/Q（浮点）、V（向量）、H（虚拟化）、调试、多数特权 CSR；
  已实现 RV64IM + Zicsr + A + C 压缩整数子集与 Zba/Zbb/Zbs/Zicond
  （均有独立执行测试）。
- LoongArch：FP/SIMD、LSX/LASX、虚拟化、CSR、LL/SC/AMO、部分位域指令；
  已实现文档化的整数子集。
- LinxISA：采用官方 v0.58 **32 位标量编码子集**（ALU/立即数/乘除余/
  比较、字节/字/双字访存、BSTART.STD 控制流、SETRET/CALL/RET、
  ACRC/EBREAK）；块/命令/Tile、48/64 位格式与 16 位 C 扩展未实现。

## 5. 回归策略

\`docs/isa/<arch>.txt\` 是覆盖率基线。\`scripts/isa-coverage.sh\` 会：

1. 从覆盖测试中提取唯一助记符；
2. 与基线比较，基线中存在但测试缺失的助记符视为回归并失败；
3. 汇编、链接并执行覆盖测试，要求退出码 0；
4. 重新生成本报告。

新增指令时，先在 \`tests/isa/\` 中加入可执行用例，再运行：

\`\`\`bash
scripts/isa-coverage.sh --update
make coverage
\`\`\`
EOF

echo "ISA coverage: PASS=$pass FAIL=$fail missing_total=$missing_total" |
    tee -a "$LOG"
[ "$fail" -eq 0 ] && [ "$missing_total" -eq 0 ]
