#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# linxisa-official-gap.sh - compare this project's LinxISA implementation
# against the public v0.58 specification.
#
# The `linxisa` target implements the official v0.58 32-bit scalar encodings
# for a documented subset (see scripts/linxisa-completeness.sh).  The
# official catalog contains 794 forms (473 scalar, 105 command, 119 tile,
# 50 reservations) with 16/32/48/64-bit block-structured instructions.
# This script reports scalar encoding coverage, name overlap (when the
# catalog JSON is supplied) and the unimplemented command/tile families.
#
# Usage:
#   OFFICIAL_SPEC=/path/linxisa-v0.58.json scripts/linxisa-official-gap.sh
#
# If the JSON is absent, the script uses the vendored v0.58 summary counts
# and reports that exact name overlap was not computed.
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
mkdir -p docs logs docs/linxisa
LOG="$ROOT/logs/linxisa-official-gap.log"
: > "$LOG"
SUMMARY="$ROOT/docs/linxisa/official-v0.58-summary.json"
REPORT="$ROOT/docs/LINXISA_OFFICIAL_GAP.md"
CANON="$ROOT/build/isa/linxisa_canonical.txt"
SPEC="${OFFICIAL_SPEC:-}"
[ -z "$SPEC" ] && [ -f "$ROOT/build/linxisa-official/linxisa-v0.58.json" ] && \
    SPEC="$ROOT/build/linxisa-official/linxisa-v0.58.json"

TS=$(date '+%Y-%m-%d %H:%M:%S %z')
echo "linxisa official gap audit $TS (spec=${SPEC:-none})" | tee -a "$LOG"

python3 - "$SUMMARY" "$REPORT" "$CANON" "$SPEC" "$TS" <<'PY' | tee -a "$LOG"
import json, os, sys, re, collections
summary_path, report_path, canon_path, spec_path, ts = sys.argv[1:6]
summary = json.load(open(summary_path, encoding='utf-8'))

canon = []
if os.path.exists(canon_path):
    canon = [l.strip().lower() for l in open(canon_path) if l.strip()]
else:
    fallback_path = os.path.join(os.path.dirname(report_path), 'isa', 'linxisa.txt')
    if os.path.exists(fallback_path):
        canon = [l.strip().lower() for l in open(fallback_path) if l.strip()]
if len(canon) == 0:
    print(f"gap: canonical mnemonic list is empty (checked {canon_path} and docs/isa/linxisa.txt)", file=sys.stderr)
    sys.exit(1)
canon_set = set(canon)

official = None
groups = collections.Counter()
overlap_by_group = collections.Counter()
group_of = {}
all_official = set()
status_counts = collections.Counter()
if spec_path and os.path.exists(spec_path):
    try:
        spec = json.load(open(spec_path, encoding='utf-8'))
        official = spec
    except Exception as e:
        print(f"gap: cannot parse spec {spec_path}: {e}", file=sys.stderr)
if official:
    for ins in official.get('instructions', []):
        mn = (ins.get('mnemonic') or '').lower()
        if not mn:
            a = ins.get('asm', '')
            mn = (a.split()[0] if a else '').lower()
        if not mn:
            continue
        all_official.add(mn)
        g = ins.get('semantic_group') or ins.get('semantic_family') or 'OTHER'
        groups[g] += 1
        if mn in canon_set:
            overlap_by_group[g] += 1
        status_counts[ins.get('status', '')] += 1

forms = summary.get('forms', {})
lines = []
lines.append('# LinxISA 官方规范 vs 本项目实现：覆盖率差距分析')
lines.append('')
lines.append(f'- 生成时间：{ts}')
lines.append('- 官方规范：LinxISA v0.58（0.58.7），'
             f"共 **{summary['instruction_count']}** 个指令形式")
lines.append('  （scalar %d / command %d / tile %d / extension reservations %d），'
             '指令长度 %s 位。' %
             (forms.get('scalar', 0), forms.get('command', 0),
              forms.get('tile', 0), forms.get('extension_reservations', 0),
              '/'.join(str(x) for x in summary.get('instruction_lengths_bits', []))))
lines.append('- 更新规范：v0.59.2 离线 HTML 参考含 '
             f"{summary.get('later_profile', {}).get('html_reference_forms', 1306)} "
             '个形式、119 个 Tile 操作。')
lines.append('- 本项目 `linxisa`：**官方 v0.58 32 位标量编码子集**，'
             f'契约 {len(canon)} 个助记符，使用官方 opcode/字段布局。')
lines.append('')
lines.append('## 1. 覆盖率结论')
lines.append('')
lines.append('| 维度 | 结果 | 说明 |')
lines.append('|---|---|---|')
lines.append(f'| 官方标量形式编码覆盖 | **{len(canon)} / {forms.get("scalar", 473)}** |'
             ' ALU/立即数/乘除余/比较/访存/BSTART 控制流/SETRET/ACRC/EBREAK；'
             ' 均按 `opcodes/lx_32.opc` 编码 |')
lines.append(f'| 官方全部形式（含 command/tile） | **{len(canon)} / '
             f'{summary["instruction_count"]}** | command/Tile/SFU/CUBE、'
             '48/64 位格式与 16 位 C 扩展未实现 |')
if official:
    exact = all_official & canon_set
    lines.append(f'| 助记符名称级交集 | **{len(exact)} / {len(all_official)}'
                 f'（{100.0*len(exact)/max(1,len(all_official)):.1f}%）** |'
                 ' 名称交集不代表全部语义/编码已实现 |')
else:
    lines.append('| 助记符名称级交集 | 未计算 | 未提供官方 catalog JSON '
                 '（设置 `OFFICIAL_SPEC`） |')
lines.append('')
lines.append('> 结论：本项目采用**官方 v0.58 '
             '32 位标量编码**，但仍是标量子集；块结构 command、Tile/SFU/CUBE'
             ' 引擎和 48/64 位格式不在当前教学实现范围内。')
lines.append('')
lines.append('## 2. 官方功能类别与本项目状态')
lines.append('')
lines.append('| 官方类别 | 官方形式数 | 名称交集 | 本项目状态 |')
lines.append('|---|---|---|---|')
if official:
    for g, n in groups.most_common():
        ov = overlap_by_group[g]
        st = ('部分实现（官方标量编码）' if ov else '未实现')
        lines.append(f'| {g} | {n} | {ov} | {st} |')
else:
    for g, n in [('Scalar ALU / integer / memory / BRU', forms.get('scalar', 473)),
                 ('Command / block (B.*)', forms.get('command', 105)),
                 ('Tile (T.*/VEC/SFU/CUBE)', forms.get('tile', 119)),
                 ('Extension reservations', forms.get('extension_reservations', 50))]:
        st = ('部分实现：32 位标量 ALU/访存/BSTART/SETRET/ACRC（官方编码）'
              if g.startswith('Scalar') else '未实现')
        lines.append(f'| {g} | {n} | - | {st} |')
lines.append('')
lines.append('## 3. 名称与语义映射示例')
lines.append('')
lines.append('| 官方助记符 | 本项目 | 说明 |')
lines.append('|---|---|---|')
for row in [
    ('ADD / ADDI / SUBI / LUI', 'add / addi / subi / lui',
     '官方字段：SrcL/SrcR/RegDst、uimm12/simm12'),
    ('CMP.EQ/NE/LT/GE/LTU/GEU', 'cmp.* 与 cmp.*i', '写入布尔结果'),
    ('SETC.* / BSTART.STD COND', 'setc.* / bstart.std cond', '条件提交+块分裂'),
    ('SETRET / BSTART.STD CALL/RET', 'jal / call / ret', '返回地址与函数返回'),
    ('LDI.U/SDI.U/LBI/LBUI/SBI', 'ldi.u/sdi.u/lbi/lbui/sbi', '非缩放字节偏移访存'),
    ('FENTRY / FRET.STK', '（显式标量栈帧）', '未实现可重启帧命令'),
    ('TLOAD/TSTORE/T* / VEC/SFU/CUBE', '（无）', 'Tile/向量/SFU/CUBE 未实现'),
]:
    lines.append('| %s | %s | %s |' % row)
lines.append('')
lines.append('## 4. 进一步收敛建议')
lines.append('')
lines.append('1. **已完成**：官方 32 位标量 ALU/立即数/乘除余/比较/访存、'
             'BSTART.STD 控制流、SETRET/CALL/RET、ACRC/EBREAK 编码与执行；'
             '编译器、CRT、libmyc、模拟器与反汇编器均按官方规范实现。')
lines.append('2. **中期**：补齐 FENTRY/FRET.STK、SETC.TGT/BSTART.STD RET 的'
             '完整块语义、16 位 C 扩展和 48/64 位长格式。')
lines.append('3. **长期**：command/tile 引擎（B.* 描述符、TLOAD/TSTORE、'
             'VEC/SFU/CUBE）需要独立的数据通路与执行模型。')
lines.append('')
lines.append('## 5. 复现')
lines.append('')
lines.append('```bash')
lines.append('make linxisa-test        # 官方标量编码审计与执行测试')
lines.append('make linxisa-gap         # 生成本报告')
lines.append('OFFICIAL_SPEC=/path/linxisa-v0.58.json make linxisa-gap')
lines.append('```')
open(report_path, 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
print(f"gap: wrote {report_path}; official_forms={summary['instruction_count']}; "
      f"official_mnemonics={len(all_official) if official else 'n/a'}; "
      f"canonical={len(canon)}")
PY

echo "report: $REPORT" | tee -a "$LOG"
