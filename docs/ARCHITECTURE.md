# 工具链架构与实现说明

## 1. 总流水线

```
 test.c
   │  mycpp（include/宏/条件编译）
   ▼
 test.i
   │  mycc 前端（lex/parse）
   ▼
 AST ──emit.c──► 栈式 IR ──(-O1 窥孔)──► 目标汇编文本（.s）
   │                              │
   │                              ▼
   │                        myas（按架构编码）
   │                              │
   │                              ▼
   │                     ELF64 ET_REL（.o）
   │                              │
   │        crt/*.o + myapp.o + libmyc.a
   │                              ▼
   └──────────────────────► myld（布局/解析/重定位）
                                  │
                                  ▼
                     ELF64 ET_EXEC（静态，两段 PT_LOAD）
                                  │
                                  ▼
                       myrun（取指/译码/执行/系统调用）
```

驱动 `mycc` 在链接模式下自动追加：

```
Scrt1.o crti.o crtbeginS.o  <用户 .o>  crtendS.o crtn.o  libmyc-<arch>.a
```

## 1.1 预处理器（mycpp）

驱动在编译 `.c` 前自动执行：

```
mycpp -E [-I dir] [-D name[=val]] [-U name] -o file.i file.c
```

实现要点（`src/pp.c`）：

- 先做反斜杠换行续接，再用状态机移除 `//` 与 `/* */` 注释（保留换行）；
- 逐行处理：`#` 开头进入伪指令，否则在“当前条件为真”时做宏展开
  （对象宏、函数宏与 `...` 可变参数宏；函数宏解析实参、展开实参后代入
  宏体，`__VA_ARGS__` 展开为余下实参的逗号连接；`__LINE__`/`__FILE__`
  在展开阶段替换为当前行号与带引号的文件名）；
- 条件栈保存 `parent/taken/seen_else`，支持任意嵌套（上限 128）；
- `#if` 先替换 `defined(NAME)`，再展开宏，最后用小型递归下降求值；
- `#include` 解析为相对当前文件或 `-I` 目录，递归处理，深度上限 64；
- `#pragma once` 用 `realpath` 去重；包含保护宏照常工作；
- 日志写入 `logs/mycpp.log`。

## 2. 前端与 IR

- `lex.c`：手写词法分析，记录行号。
- `parse.c`：递归下降，生成 `Expr`/`Stmt` AST；函数级符号表，另含
  类型表（typedef/struct tag）与枚举常量表。类型系统支持
  `int/long/unsigned/char/unsigned char/void`、指针、数组、结构体/联合，
  并计算大小与对齐。
- `emit.c`：把 AST 降低为**栈式 IR**，每个表达式恰好留下一个 64 位值在
  求值栈上；随后按目标架构把 IR 展开为汇编文本。

IR 指令（`src/cc/emit.c`）：

```
IMM LOAD_FP STORE_FP LEA_FP LEA_SYM LOAD_SYM STORE_SYM
LOAD_PTR STORE_PTR ADD SUB MUL DIV DIVU MOD MODU AND OR XOR
SHL SHR SAR NEG NOT CAST DUP CMP JMP JZ JNZ CALL VACALL RET POP LABEL
```

- `VACALL` 用于 `printf`：参数已按左到右压在求值栈上，降低时把
  “最后一个参数的地址 + 参数个数”传给 `my_vprintf`，再由运行时按格式串
  读取 8 字节槽；调用后清理原始参数。

- `CAST` 负责 `char`/`unsigned char` 的 8 位截断与扩展；
- `DUP` 用于 `switch` 先求值一次再逐 case 比较；
- `SAR`/`SHR` 区分算术/逻辑右移，`DIVU`/`MODU` 为无符号除模；
- `LOAD_PTR` 的宽度（1/8）与符号性通过 IR 的 `a`/`c` 字段携带。

聚合对象（数组/结构体）不整体装载，而是先求地址，再按成员/元素宽度
访问；因此 `gen_addr` 统一处理变量、解引用、下标与成员。

这种设计让五个后端各自只需要约 200 行文本生成代码，便于逐条对比 ISA
差异；代价是代码质量较低（大量 push/pop）。

### 2.1 `-O1` 窥孔优化

`ir_optimize()` 在 IR 上做三件事：

1. **常量折叠**：`IMM a; IMM b; ADD/SUB/.../CMP` → `IMM result`；
2. **死值消除**：若一个纯产生值的 IR 紧跟 `POP`，删除两者；对
   `STORE_PTR` 清除 keep 标志；对 `CALL/LOAD_PTR/DIV/MOD` 保留执行但
   不再压栈（`b` 作为 discard 标志），从而不改变可见副作用；
3. **跳转消除**：`JMP L` 后紧跟 `LABEL L` 时删除跳转。

只做局部（相邻 IR）优化，不做寄存器分配、循环优化或跨基本块分析。
测试会校验 `-O1` 与 `-O0` 输出一致且 `.text` 不增大。

## 3. 栈帧与调用约定

每个函数保存 `fp`（帧指针）和返回地址，局部变量使用负偏移。
`local_base` 是架构相关的第一个局部变量偏移：

| 架构 | fp | 返回寄存器 | 暂存寄存器 | local_base | 参数 i 的偏移（N 个参数） |
|---|---|---|---|---|---|
| x86-64 | `rbp` | `rax` | `rax rcx rdx` | 8 | `16 + 8*(N-1-i)` |
| AArch64 | `x29` | `x0` | `x9 x10 x11` | 8 | `16 + 8*(N-1-i)` |
| RISC-V | `s0` | `a0` | `t0 t1 t2` | 24 | `8*(N-1-i)` |
| LoongArch | `$fp` | `$a0` | `$t0 $t1 $t2` | 24 | `8*(N-1-i)` |
| LinxISA | `s0` | `a0` | `x0 x1 x2` | 24 | `8*(N-1-i)` |

`main` 是唯一由运行时调用的入口：`__libc_start_main` 总是压入
`argc/argv/envp` 三个槽，因此编译器对 `main` 的参数偏移按 3 槽计算。
声明为 `main(void)` 或 `main(argc,argv)` 的程序仍能正确读取前两个
参数，`main(argc,argv,envp)` 可读取环境向量指针。

参数 i 的偏移公式来自“从左到右压栈”的约定：
```
调用者：push arg0; push arg1; ...; push argN-1; call
被调用者：fp 指向保存的帧/返回地址附近
```

- x86-64 的 `call` 把返回地址压栈，AArch64 的 `bl` 写入 `x30`；
  两者都在入口保存 `fp/ra` 后使参数位于 `fp+16` 起。
- RISC-V/LoongArch/LinxISA 的链接寄存器不在栈上：RISC-V/LoongArch 使用
  `ra`，LinxISA 使用 `SETRET` 写入 `ra` 并通过 `SETC.TGT ra` +
  `BSTART.STD RET` 返回；`ra/s0` 保存在 `fp-8/fp-16`，参数从 `fp+0` 起。

栈帧大小（按对象实际大小分配，标量占 8 字节槽）：

```
frame = align_up(local_base + Σ align_up(max(sizeof(local),8),8), 16)
```

局部对象的偏移取对象**低地址**，因此数组/结构体的正向下标始终落在
帧内；多个对象从第一个安全槽开始向下依次排布。

## 4. ELF 目标文件格式

`myas` 输出标准 ELF64 `ET_REL`，固定 14 个节（不含索引 0 的空节）：

| 节 | 类型 | 用途 |
|---|---|---|
| `.text` | PROGBITS + AX | 指令 |
| `.rodata` | PROGBITS + A | 字符串字面量 |
| `.data` | PROGBITS + AW | 已初始化全局变量 |
| `.bss` | NOBITS + AW | 未初始化全局变量 |
| `.rela.text`/`.rela.data`/`.rela.rodata`/`.rela.init`/`.rela.fini` | RELA | 重定位 |
| `.symtab`/`.strtab`/`.shstrtab` | - | 符号与字符串 |

本项目的三种重定位（`include/obj.h`）：

| 值 | 名称 | 语义 |
|---|---|---|
| 32 | `FIX_ABS_INSN` | 把绝对地址写入一条“加载立即数”指令序列 |
| 33 | `FIX_ABS64` | 把绝对地址写入 8 字节数据（`.quad sym`） |
| 34 | `FIX_BRANCH` | 写入 PC 相对分支/调用位移 |

> 值 32/33/34 与部分官方架构的重定位号重叠，`readelf -r` 可能显示官方
> 名称；`myld` 只使用自己的语义。这是教学项目中“私有重定位”的取舍。

### 4.1 绝对地址指令序列

| 架构 | 序列 | 长度 | 补丁位置 |
|---|---|---|---|
| x86-64 | `mov r64, imm64` | 10 | 第 3..10 字节 |
| AArch64 | `movz xd,#lo16` + `movk xd,#hi16,lsl#16` | 8 | 两个字中各自的 imm16 字段 |
| RISC-V | `lui rd,hi20` + `addi rd,rd,lo12` | 8 | U 型/I 型立即数字段 |
| LinxISA | `lui hi20,->rd` + `addi rd,lo12,->rd` | 8 | 官方 LUI/ADDI 字段 |
| LoongArch | `lu12i.w rd,hi20` + `ori rd,rd,lo12` | 8 | 2RI12 立即数字段 |

所有镜像地址都小于 2 GiB，因此 AArch64 只补低 32 位；x86-64 支持完整
64 位立即数。

### 4.2 分支补丁

| 架构 | 指令 | 位移字段 |
|---|---|---|
| x86-64 | `call rel32`, `jmp rel32`, `jcc rel32` | 32 位 |
| AArch64 | `b/bl` imm26、`cbz/cbnz` imm19、`b.cond` imm19 | 26/19 位 |
| RISC-V | `jal` J 型 imm20、`beq/bne/blt/bge` B 型 imm13 | 20/13 位 |
| LinxISA | `BSTART.STD DIRECT/COND/CALL` simm17（半字缩放） | 17 位 |
| LoongArch | `b/bl` imm26、`beq/bne/blt/bge` imm16 | 26/16 位 |

## 5. 链接布局

`myld` 生成静态 `ET_EXEC`：

```
文件偏移 0        ELF 头 + 2 个程序头
        0xb0      .text
                  .rodata
        页对齐      .data
                  （.bss 只占 memsz）
```

- 段 0：`R+X`，文件偏移 0，包含头、`.text`、`.init`、`.fini`、`.rodata`。
- 段 1：`R+W`，页对齐，包含 `.data` 与 `.bss`。
- 优先装载基址：x86-64/AArch64/LoongArch/LinxISA 为 `0x400000`，
  RISC-V 为 `0x10000`。
- 入口符号默认 `_start`，位于 `Scrt1.o`。

同一节的多个输入对象按 `.text` 16、`.init/.fini` 4、其余 8 字节对齐
拼接。符号解析支持普通 ELF 对象与 `ar` 归档：归档成员**按未定义符号
选择性提取**，并迭代到定点；`-u sym` 可强制拉取，`-Map file` 记录段
布局、符号及每个成员的 `[pulled]/[skipped]` 状态。详见 `docs/LINKER.md`。

## 6. 启动文件与最小运行时

启动链参考 glibc/gcc 静态链接流程（详见 `docs/CRT.md`）：

- `Scrt1.o`：`_start` 解析初始栈 `[argc][argv...][NULL][envp...]`，
  计算 `envp` 后调用 `__libc_start_main(argc, argv, envp)`，最后把
  `main` 的返回值交给 `my_exit`。
- `crti.o`：`.init` 中 `_init` 序言、`.fini` 中 `_fini` 序言（保存
  `ra/fp` 或 `rbp`）。
- `crtn.o`：对应尾声（恢复寄存器并 `ret`），与 `crti.o` 包住应用
  构造函数/析构函数调用。
- `crtbeginS.o`/`crtendS.o`：`__dso_handle`、`__TMC_END__` 及
  `.init/.fini` 结束标记。
- `start.o`（打包进 `libmyc-<arch>.a`）：C 实现的
  `__libc_start_main`，依次执行 `_init()` → `main(argc, argv, envp)` →
  `_fini()`，并设置全局 `__environ`/`environ`，提供 `getenv()`。
- `runtime.s`（各架构 `crt/<arch>/runtime.s`，与 `lib/*.o` 一起打包为
  `libmyc-<arch>.a`）：提供 `my_write/my_read/my_open/my_close/my_lseek/`
  `my_brk/my_fstat/my_mmap/my_munmap/my_exit` 等系统调用包装与基础输出。
- `lib/` 运行时库源码：`start.c`（`__libc_start_main`/`getenv`）、
  `printf.c`（`printf`/`vprintf`/`my_printf`）、`string.c`、`stdlib.c`
  （含 `malloc/calloc/realloc/free` 空闲链表堆分配器）、`ctype.c`、
  `softfloat.c`（软浮点）；头文件位于 `sysinclude/`（含 `sys/mman.h`、
  `sys/stat.h`、`sys/types.h`、`fcntl.h`、`stdlib.h`、`stdio.h` 等）。
- 应用对象 `myapp.o`：由 `mycc -c` 生成；`__attribute__((constructor))`
  与 `((destructor))` 会分别生成 `.init`/`.fini` 调用片段。

## 7. 模拟器

`myrun`（`src/emu_common.c` + 各 `targets/*.c` 的 `emu` 函数）：

- 装载 `PT_LOAD` 段到 64 MiB 平坦内存，并按 4 KiB 页记录 `R/W/X` 权限；
  `.text/.rodata` 只读可执行，`.data/.bss` 可写，写只读页触发陷阱；
- 栈顶 4 KiB 为保护页，其下 1 MiB 为 `R+W`；堆 `brk` 从镜像末尾向栈
  方向增长，二者之间保留 64 KiB 间隙；
- 初始栈按 Linux 风格布置 `[argc][argv...][NULL][envp...][NULL]`，
  `Scrt1` 读取 `argc/argv` 后按本项目的压栈约定传给 `main`；
- 系统调用共 12 个：`read/write/open/openat/close/lseek/brk/getpid/exit/fstat/mmap/munmap`；文件描述符 0/1/2 为标准流，3–31 映射宿主机文件；支持匿名 `mmap` 窗口与 `--rootfs/--fs-ro/--fs-none` 文件系统隔离参数；
- 取指-译码-执行，最多 50,000,000 条指令；
- 访存越界/权限失败记录 `trap cause`（5=load/7=store）与地址，退出码 125；
  未实现系统调用 127，除零 136，指令上限 124；
- 客户机退出码作为模拟器进程退出码，便于 shell 测试。

详细内存/系统调用/陷阱语义见 `docs/EMULATOR.md`；每架构寄存器与指令见
`docs/ISA_SUBSETS.md`。

## 8. 日志与可观测性

每个工具通过 `log_open(tool, arch)` 写入 `logs/<tool>-<arch>.log`：

- 预处理器记录 include、宏定义、`#if` 求值与错误；
- 驱动记录命令行、函数栈帧、IR 条数（优化前后）、工具调用与退出码；
- 汇编器记录指令/符号/重定位计数；
- 链接器记录每个输入的大小、段布局、重定位数、入口；
- 模拟器记录 PT_LOAD、write/exit、最终指令数与退出码。

`MULTIISA_LOGDIR` 可重定向日志目录，测试脚本用它保证所有日志集中在
项目根 `logs/`。
