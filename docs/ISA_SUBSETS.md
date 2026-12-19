# 五种指令集的教学子集

> 覆盖率矩阵、助记符清单与回归基线见 `docs/ISA_COVERAGE.md` 和
> `docs/isa/<arch>.txt`；`make coverage` 会执行并校验它们。

本项目为每种架构实现**恰好够用的指令子集**：编译器只会生成这些指令，
汇编器只会编码这些指令，模拟器只会译码这些指令。这样三条路径可以互相
验证，也便于课堂逐条对照。

> 这些子集不是完整 ISA，不能运行真实 Linux 用户态程序。x86-64 与
> RISC-V 的编码遵循公开规范；AArch64 采用标准 A64 编码；LoongArch 采用
> 公开格式下的子集（已与 GNU as 逐字节核对）。
> **LinxISA 注意**：官方 LinxISA 已有公开规范
> （<https://github.com/LinxISA/linx-isa/tree/main/isa>，v0.58 共 794 个
> 形式，16/32/48/64 位块结构 ISA）。本项目 `linxisa` 采用官方
> **32 位标量编码子集**（`opcodes/lx_32.opc`），块/命令/Tile 与
> 48/64 位格式不在本教学子集范围内；差距见 `docs/LINXISA_OFFICIAL_GAP.md`。

---

## 1. 通用约定

- 所有整数与地址为 64 位；内存小端。
- 寄存器 0 在 RISC-V/LinxISA/LoongArch 中恒为零。
- 栈向低地址增长，16 字节对齐（模拟器不强制检查）。
- 系统调用：

| 架构 | write 号 | exit 号 | 参数寄存器 |
|---|---|---|---|
| x86-64 | 1 | 60 | `rdi rsi rdx` |
| AArch64 | 64 | 93 | `x0 x1 x2` |
| RISC-V | 64 | 93 | `a0 a1 a2`, 号在 `a7` |
| LoongArch | 64 | 93 | `$a0 $a1 $a2`, 号在 `$a7` |
| LinxISA | 64 | 93 | `a0 a1 a2`, 号在 `a7` |

---

## 2. x86-64

### 2.1 寄存器

`rax rcx rdx rbx rsp rbp rsi rdi r8..r15`，8 位别名 `al cl dl bl` 等。

### 2.2 汇编语法（简化 Intel 风格）

```asm
mov rax, 123
mov rax, symbol          // 绝对地址，生成 REX.W B8+rd imm64
mov rax, rcx
mov rax, [rbp-8]
mov [rbp-8], rax
mov [rax], rcx
mov [rax], cl
movsx rax, byte [rax]
movzx rax, al
lea rax, [rbp-8]
add/sub/and/or/xor/cmp rax, rcx
add rsp, 16              // 立即数形式：81 /0 id
imul rax, rcx
idiv rcx
neg/not rax
shl/shr rax, cl
test rax, rax
sete/setne/setl/setle/setg/setge al
jmp/je/jne/jl/jle/jg/jge label
call label
ret / leave / syscall / cqo / nop
push/pop rax
```

### 2.3 算术、位操作与条件传送扩展

- ALU：`adc/sbb`、`inc/dec`、`mul/div`（无符号）、单操作数 `imul`、
  `rol/ror`（立即数与 CL）
- 位操作：`bsf/bsr`、`bswap`、`xchg`、全部 `setcc`、全部 `cmovcc`
- 数据：`movsxd`、`movzx/movsx` 16 位、`test imm`、`push imm`、
  `mov [mem], imm32`
- 系统/杂项：`clc/stc/cmc`、`int3`、`hlt`

### 2.3.1 进阶位域与原子交换指令

- 三操作数 `imul r, r/m, imm8/imm32`（`6B/69 /r`）
- 双精度移位 `shld/shrd`（`0F A4/AC /r ib`）
- 位测试/修改 `bt/bts/btr/btc`（寄存器与立即数形式）
- 交换/比较交换 `xadd/cmpxchg`
- 带进位循环 `rcl/rcr`（立即数 1 与 CL）
- 以上编码均与 GNU `x86_64-linux-gnu-as` 逐字节核对。

### 2.4 编码

| 指令 | 编码 |
|---|---|
| `mov r64, imm64` | `REX.W B8+rd imm64` |
| `mov r/m64, r64` | `REX.W 89 /r` |
| `mov r64, r/m64` | `REX.W 8B /r` |
| `mov r/m8, r8` | `88 /r` |
| `movsx/movzx` | `REX.W 0F BE/B6 /r` |
| `lea` | `REX.W 8D /r` |
| ALU reg,reg | `01/29/21/09/31/39`（add/sub/and/or/xor/cmp） |
| ALU reg,imm32 | `REX.W 81 /subop id` |
| `imul` | `0F AF /r` |
| `idiv` | `REX.W F7 /7` |
| `setcc` | `0F 90+cc /0` |
| `jcc rel32` | `0F 80+cc rel32` |
| `call/jmp rel32` | `E8/E9 rel32` |
| `syscall` | `0F 05` |

栈帧：`push rbp; mov rbp,rsp; sub rsp,frame`；局部变量 `[rbp-8]` 起，
参数 `[rbp+16+8*(N-1-i)]`。

---

## 3. AArch64 (ARMv8-A, A64)

### 3.1 寄存器

`x0..x30`、`sp`/`xzr`、32 位视图 `w0..w30`；本项目使用
`x9/x10/x11` 作为暂存，`x29` 为帧指针，`x30` 为链接寄存器。

### 3.2 汇编子集

```asm
mov x9, 123              // movz/movk 序列
mov x9, symbol           // movz+movk + ABS 重定位
mov x9, x10
mov x29, sp              // add x29, sp, #0
mov sp, x29
add/sub x9, x29, #16
add/sub x9, x9, x10
cmp x9, x10
cset x9, lt
neg x9, x9
mul / sdiv / msub x9, x11, x10, x9
and / orr / eor / lsl / lsr x9, x9, x10
cbz/cbnz x9, label
b / bl label
ret
svc #0
stp/ldp x29, x30, [sp, #0]
ldr/str x9, [x29, #16]
ldrb/strb w9, [x11, #0]
ldrsb x9, [x10, #0]
```

### 3.3 算术、访存与系统指令扩展

- `movn/movz/movk`、`adds/subs`、`cmn`、`adc/sbc/adcs/sbcs`
- `udiv`、`madd/mneg`、`asr/ror`、`sxtb/sxth/sxtw`、`uxtb/uxth`
- 立即数移位 `lsl/lsr/asr`、`ubfm/sbfm/ubfx/sbfx`
- 加载/存储：`ldrh/strh/ldrsh/ldrsw`、`ldr/str w`、`ldur/stur`
- 控制流：`br/blr`、`tbz/tbnz`、`csel/csinc/csinv/csneg`、`adr`
- 系统：`dmb/dsb/isb`、`brk/hlt`

### 3.3.1 逻辑立即数、位操作与条件比较

- 逻辑立即数：`and/orr/eor/ands/tst xN, xM, #bitmask`（自动搜索
  N:immr:imms 编码）
- 位域/位操作：`extr`、`rev/rev16/rev32`、`clz`、`rbit`
- 条件比较：`ccmp/ccmn`
- 非缩放字节/半字：`ldurb/ldurh/sturb/sturh`
- 说明：逻辑立即数与上述编码已与 GNU `aarch64-linux-gnu-as` 逐字节核对。

### 3.4 编码基值

| 指令 | 基值/格式 |
|---|---|
| `movz/movk` 64 位 | `0xD2800000 / 0xF2800000`，hw 在 [22:21]，imm16 在 [20:5] |
| `add/sub imm` | `0x91000000 / 0xD1000000`，imm12 在 [21:10] |
| `add/sub reg` | `0x8B000000 / 0xCB000000` |
| `mul` | `0x9B007C00` |
| `sdiv` | `0x9AC00C00` |
| `msub` | `0x9B008000` |
| `and/orr/eor` | `0x8A000000/0xAA000000/0xCA000000` |
| 逻辑立即数 | `0x92000000/0xB2000000/0xD2000000/0xF2000000 | N<<22 | immr<<16 | imms<<10` |
| `extr` | `0x93C00000 | Rm<<16 | lsb<<10 | Rn<<5 | Rd` |
| `rev/rev16/rev32/clz/rbit` | `0xDAC00C00/0xDAC00400/0xDAC00800/0xDAC01000/0xDAC00000 | Rn<<5 | Rd` |
| `ccmp/ccmn` | `0xFA400000/0xBA400000 | Rm<<16 | cond<<12 | nzcv<0..3> | Rn<<5` |
| `ldurb/ldurh/sturb/sturh` | `0x38400000/0x78400000/0x38000000/0x78000000 | imm9<<12` |
| `lsl/lsr` | `0x9AC02000/0x9AC02400` |
| `cmp` | `0xEB00001F`（subs xzr） |
| `cset` | `0x9A9F07E0 | invcond<<12` |
| `cbz/cbnz` | `0xB4000000/0xB5000000 | imm19<<5 | Rt` |
| `b/bl` | `0x14000000/0x94000000 | imm26` |
| `ret` | `0xD65F0000 | Rn<<5` |
| `svc` | `0xD4000001` |
| `ldr/str` 64 位 | `0xF9400000/0xF9000000`（imm12 以 8 缩放） |
| `ldrb/strb` | `0x39400000/0x39000000` |
| `ldrsb` | `0x39800000` |
| `stp/ldp` | `0xA9000000/0xA9400000` |

栈帧：`sub sp,sp,#16; stp x29,x30,[sp]; mov x29,sp; sub sp,sp,#frame`；
局部变量 `[x29-8]` 起，参数 `[x29+16+8*(N-1-i)]`。

---

## 4. RISC-V 64（RV64I + M 子集）

### 4.1 寄存器

标准 ABI 名称：`zero ra sp gp tp t0-t6 s0-s11 a0-a7`，`s0` 为帧指针。

### 4.2 指令

```asm
li rd, imm          // addi 或 lui+addi
la rd, symbol       // lui+addi + ABS 重定位
mv rd, rs
addi rd, rs, imm
xori / sltiu / ori / andi
add/sub/mul/div/rem/and/or/xor/sll/srl/slt/sltu
ld/lb/lbu/ldw/sd/sb/sw
lui
beq/bne/blt/bge/bltu/bgeu rs1, rs2, label
jal rd, label
jalr rd, offset(rs1)
j label             // jal zero
ret                 // jalr zero,0(ra)
ecall
```

### 4.3 RV64M / Zicsr / A 扩展覆盖

在 RV64I 基础上补齐：

- `auipc`、`slti`、`slli/srli/srai`、`addiw/slliw/srliw/sraiw`
- 全部宽度的载入/存储：`lh/lhu/lwu`、`sh`
- M 扩展：`mulh/mulhsu/mulhu/divu/remu`
- Zicsr：`csrrw/csrrs/csrrc` 与立即数变体、`rdcycle/rdtime/rdinstret`
- A 扩展：`lr/sc` 与全部 `amo*.w/d`
- `fence/fence.i/ebreak`、分支/调用伪指令（`bgt/ble/call/tail/jr`）

### 4.4 编码

标准 RV64 编码：

- R 型：`funct7[31:25] rs2[24:20] rs1[19:15] funct3[14:12] rd[11:7] opcode[6:0]`
- I 型：`imm[11:0][31:20] rs1 funct3 rd opcode`
- S 型：`imm[11:5] rs2 rs1 funct3 imm[4:0] opcode`
- B 型：`imm[12|10:5] rs2 rs1 funct3 imm[4:1|11] opcode`
- U 型：`imm[31:12] rd opcode`
- J 型：`imm[20|10:1|11|19:12] rd opcode`

| 组 | opcode |
|---|---|
| ALU reg | `0x33`（M 扩展 funct7=1） |
| ALU imm | `0x13` |
| load | `0x03` |
| store | `0x23` |
| branch | `0x63` |
| lui | `0x37` |
| jal/jalr | `0x6F/0x67` |
| ecall | `0x73` |

栈帧：`addi sp,-16; sd ra,8(sp); sd s0,0(sp); addi s0,sp,16; addi sp,-frame`；
局部变量 `[s0-24]` 起，参数 `[s0+8*(N-1-i)]`。

---

## 5. LoongArch 64（教学子集）

### 5.1 寄存器

`$zero $ra $tp $sp $a0-$a7 $t0-$t8 $fp $s0-$s8`。
本项目：`$t0=12 $t1=13 $t2=14`、`$a0=4`、`$a7=11`、`$fp=22`、`$sp=3`。

### 5.2 指令与编码

| 指令 | 编码基值 | 说明 |
|---|---|---|
| `addi.d` | `0x02C00000` | 2RI12 |
| `addi.w` | `0x02800000` | 2RI12 |
| `ori/xori/andi` | `0x03800000/0x03C00000/0x03400000` | 2RI12 |
| `lu12i.w` | `0x14000000 \| si20<<5 \| rd` | 20 位 |
| `ld.b` | `0x28000000` | 符号扩展 |
| `ld.h` | `0x28400000` | 符号扩展 |
| `ld.w` | `0x28800000` | 符号扩展 |
| `ld.d` | `0x28C00000` | 2RI12 |
| `ld.bu` | `0x2A000000` | 零扩展 |
| `ld.hu` | `0x2A400000` | 零扩展 |
| `ld.wu` | `0x2A800000` | 零扩展 |
| `st.b/st.h/st.w/st.d` | `0x29000000/0x29400000/0x29800000/0x29C00000` | 2RI12 |
| `add.d/sub.d` | `0x00108000/0x00118000` | 3R |
| `add.w/sub.w` | `0x00100000/0x00110000` | 3R |
| `slt/sltu` | `0x00120000/0x00128000` | 3R |
| `and/or/xor` | `0x00148000/0x00150000/0x00158000` | 3R |
| `sll.d/srl.d/sra.d` | `0x00188000/0x00190000/0x00198000` | 3R |
| `sll.w/srl.w/sra.w` | `0x00170000/0x00178000/0x00180000` | 3R |
| `slli.d/srli.d/srai.d` | `0x00410000/0x00450000/0x00490000 \| ui6<<10` | 立即数移位 |
| `slli.w/srli.w/srai.w` | `0x00408000/0x00448000/0x00488000 \| ui5<<10` | 32 位立即数移位 |
| `mul.d/mul.w` | `0x001D8000/0x001C0000` | 3R |
| `mulh.w/mulh.wu` | `0x001C8000/0x001D0000` | 高位乘 |
| `mulh.d/mulh.du` | `0x001E0000/0x001E8000` | 高位乘 |
| `div.w/mod.w` | `0x00200000/0x00208000` | 有符号 32 |
| `div.wu/mod.wu` | `0x00210000/0x00218000` | 无符号 32 |
| `div.d/mod.d` | `0x00220000/0x00228000` | 有符号 64 |
| `div.du/mod.du` | `0x00230000/0x00238000` | 无符号 64 |
| `ext.w.b/ext.w.h` | `0x00005C00/0x00005800 \| rj<<5 \| rd` | 符号扩展 |
| `b/bl` | `0x50000000/0x54000000 | imm26` | I26 |
| `beq/bne/blt/bge` | `0x58000000/0x5C000000/0x60000000/0x64000000` | I16 |
| `jirl` | `0x4C000000 | si16<<10 | rj<<5 | rd` | 间接跳转 |
| `syscall` | `0x002B0000` | - |

栈帧与 RISC-V 相同（`fp-24` 起始局部变量）。

> 说明：LoongArch 规范庞大，本项目只实现上述子集；编码字段按公开的
> 2RI12/3R/I26/I16 格式实现。上述编码已与 GNU `loongarch64-linux-gnu-as`
> 逐字节核对（含 3R ALU、移位、除模、加载/存储与 `ext.w.*`）。
> 若用于真实硬件，请以官方手册为准。

---

## 6. LinxISA（块结构指令集架构，官方 v0.58 标量子集）

### 6.1 定位

官方 LinxISA 已有公开规范
（<https://github.com/LinxISA/linx-isa/tree/main/isa>）：v0.58 共 794 个
指令形式（473 scalar / 105 command / 119 tile / 50 reservations），
16/32/48/64 位，块结构控制流（BSTART/BSTOP、ClockHands、TILE/SFU/CUBE）。

本项目 `linxisa` 后端使用官方 v0.58 **32 位标量编码**（来自
`opcodes/lx_32.opc`、`encoding/fields.json`、`registers/gpr_reg5.json`），
实现 ALU/立即数/乘除余/比较、字节/字/双字访存、`BSTART.STD` 控制流、
`SETRET`/`BSTART.STD CALL`/`RET`、`ACRC` 系统调用与 `EBREAK`。
编译器、CRT、libmyc、模拟器和反汇编器均采用官方 v0.58 指令编码（测试套件同时校验拒绝原始 RISC-V opcode）。
块/命令/Tile、48/64 位长格式和 16 位 C 扩展未实现。覆盖面见
`docs/LINXISA_COMPLETENESS.md` 与 `docs/LINXISA_OFFICIAL_GAP.md`。

### 6.2 官方编码要点

| 组 | 官方 opcode | 说明 |
|---|---|---|
| ALU reg | `0x05` | `add/sub/and/or/xor/sll/srl/sra`，Dest 在 bits 11..7 |
| ALU imm | `0x15` | `addi/subi/andi/ori/xori/slli/srli/srai` |
| LUI | `0x17` | `lui imm20, ->Rd`（符号扩展到 XLEN） |
| Load | `0x09/0x19/0x29` | `ld/ldi/ldi.u` 等，base+index 或 base+simm12 |
| Store | 低 15 位固定 / `0x59` | `sd` 低 15 位 `0x3049`；`sdi.u` 为立即数形式 |
| CMP | `0x45/0x55` | `cmp.eq/ne/lt/ge/ltu/geu` 及立即数形式 |
| SETC | 低 15 位固定 / `0x75` | 写提交条件，供 `BSTART.STD COND` 使用 |
| 块分裂 | `0x01` | `BSTART.STD DIRECT/COND/CALL/RET` |
| 返回 | `0x507` / `0x403B` | `SETRET` 写 ra；`SETC.TGT ra` 设置返回目标 |
| 系统 | `ACRC` / `EBREAK` | `a7` 系统调用号 + `a0..a5` 参数 + `acrc 1` |

寄存器名与 ABI 采用 `registers/gpr_reg5.json`：`R0=zero`、`R1=sp`、
`R2..R9=a0..a7`、`R10=ra`、`R11..R19=s0..s8`、`R20..R23=x0..x3`。
ELF `e_machine` 仍为 `0x4C58`（ASCII "LX" 的教学取值，非官方分配）。

### 6.3 实现完成度审计

`make linxisa-test` 与 `docs/LINXISA_COMPLETENESS.md` 验证：

- 58 个 canonical 官方标量助记符全部汇编并执行；
- 官方字段公式抽查（ADD/ADDI/ADDIW/LDI.U/SDI.U/ACRC/EBREAK）；
- 反汇编无未知 `.word`；
- 原始 RISC-V opcode（0x33/0x13/0x03/0x23/0x2F/0x67/0x6F）被模拟器
  拒绝（exit 125），未知助记符被汇编器拒绝；
- 编译器 + CRT + libmyc 的 C 程序闭环运行。

### 6.4 声明

该实现是官方 v0.58 **32 位标量子集**，不代表完整官方 ISA。块/命令/
Tile 引擎、48/64 位格式与 16 位 C 扩展不在当前教学子集范围内；后续扩展应继续
以 `opcodes/*.opc` 与 `semantics_conventions.json` 为准。

---

## 7. 模拟器实现范围

每个模拟器只译码本文档列出的指令：

- 未知指令：打印 PC 与机器码，退出码 125；
- 除零：退出码 136；
- 越界访存：退出码 125；
- 指令数超过 50,000,000：退出码 124。

模拟器不实现异常、中断、MMU、浮点、SIMD/向量、虚拟化指令。
RISC-V（riscv64）已实现 LR/SC 与 AMO 原子操作，并支持 C 压缩整数子集、
Zba/Zbb/Zbs/Zicond 位操作与基础特权/系统指令（含 Zicsr）；LinxISA 仅实现
官方 v0.58 32 位标量编码子集，未实现原子保留指令、C 压缩、位操作或特权 CSR。
