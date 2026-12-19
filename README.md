# MultiISA-toolchain 教学交叉工具链

> 当前版本：**0.7.0**（变更记录见 [CHANGELOG.md](CHANGELOG.md)）

> 标准验证环境：x86-64 Debian / Ubuntu Linux（自动化构建与测试配置见 [.github/workflows/ci.yml](.github/workflows/ci.yml)）。

一个**从零实现、可自举验证**的 GNU 风格交叉工具链教学项目。项目用 C17 编写，
运行在 x86-64 Debian 上，面向 **x86-64 / AArch64 (ARMv8) / RISC-V 64 /
LoongArch 64 / LinxISA（块结构指令集架构）** 五种指令集，把一个 C 语言程序
编译成对应架构的 ELF 可执行文件，并用本项目的进程级指令集模拟器运行验证。

> 目标不是替代 GCC/binutils，而是把“编译器 → 汇编器 → 链接器 → ELF →
> 进程模拟器”的完整链路以可读、可调试、可实验的方式呈现给本科生。

---

## 环境要求与获取

### 宿主机与依赖

- 宿主机：x86-64 Linux（CI 使用 Ubuntu 24.04）。
- 必需工具：`gcc`、`make`、`libc6-dev`、`binutils`、`python3`、`diffutils`、`file`。
- 可选工具：`libasan8`、`libubsan1`（用于 `make asan-test`）。
- 无第三方运行时库与网络依赖。

### 获取源码

```bash
git clone https://github.com/taosicheng27/MultiISA-toolchain.git
cd MultiISA-toolchain
make -j"$(nproc)"
make test
```

### 容器/CI 可复现

设置 `LC_ALL=C` 或直接使用 CI 工作流（`.github/workflows/ci.yml`）：

```bash
LC_ALL=C make ci
LC_ALL=C make asan-test
```

---

## 1. 快速开始

```bash
# 编译工具链（宿主编译器只用于编译本项目的工具本身）
make -j8

# 运行全部端到端测试（五种架构）
make test

# 汇编器/链接器错误路径测试（非法寄存器、立即数越界、重定位溢出、未定义符号）
make negative-test

# 多目标/归档链接与 binutils 输出测试（选择性提取、-u、-Map、nm/objdump/readelf）
make link-test

# 模拟器/运行时测试（argc/argv、open/read/lseek/close、brk、W^X 写保护、
# mmap/munmap/fstat 与 --rootfs/--fs-ro/--fs-none 隔离）
make runtime-test

# libmyc 运行时库（string/stdlib/ctype/malloc/printf 格式）五架构测试
make runtime-lib-test

# CRT 启动链：.init/.fini、构造函数/析构函数、__environ/getenv
make crt-test

# 真实 C 程序 tests/myrelf.x.00.c / x.01.c：五架构编译+ELF+模拟运行（-O0/-O1）
make myrelf-test

# 真实 C 程序 tests/myrelf.x.02.c：argc/argv/envp 三参数 main
make myrelf2-test

# 真实 C 程序 tests/myrelf.x.03.c：可变参数宏 + my_printf/vprintf + envp
make myrelf3-test

# 真实 C 程序 tests/myrelf.x.04.c：块作用域 + 转义 + ctype + hexdump
make myrelf4-test

# GCC 兼容 C 特性与 -O1 优化：?:、static/extern、结构体初始化/赋值、驱动选项
make gcc-test

# 全流程 CI：测试 + 覆盖率 + LinxISA 审计 + 负向测试 + 文档同步 + 发布包验证
make ci

# 用 ASan/UBSan 重编译工具并跑完整测试，最后恢复普通构建
make asan-test

# 生成指令集覆盖率报告（基线与回归检查）
make coverage

# 专门审计 LinxISA 官方 v0.58 标量子集（编码公式/执行/负向/反汇编）
make linxisa-test

# 与官方 LinxISA v0.58 规范做覆盖率差距分析（OFFICIAL_SPEC 可给完整 JSON）
make linxisa-gap

# 用任意一种架构编译并运行示例
build/bin/riscv64-linux-myos-cc -c -o myapp.o tests/myapp.c
build/bin/riscv64-linux-myos-cc -o myapp myapp.o
build/bin/riscv64-linux-myos-run myapp

# 也可以一步完成编译+链接
build/bin/x86_64-linux-myos-cc -o myapp tests/myapp.c
build/bin/x86_64-linux-myos-run myapp

# 预处理 / 条件编译 / 优化
build/bin/riscv64-linux-myos-cc -E -Iinclude -DCMDLINE tests/pp.c
build/bin/riscv64-linux-myos-cc -O1 -o myapp tests/myapp.c
```

输出：

```
Hello from multiisa toolchain!
math ok
```

五种架构的三元组：

| 架构 | 三元组 | 模拟器 |
|---|---|---|
| x86-64 | `x86_64-linux-myos` | `x86_64-linux-myos-run` |
| ARMv8/AArch64 | `aarch64-linux-myos` | `aarch64-linux-myos-run` |
| RISC-V 64 | `riscv64-linux-myos` | `riscv64-linux-myos-run` |
| LoongArch 64 | `loongarch64-linux-myos` | `loongarch64-linux-myos-run` |
| LinxISA | `linxisa-linux-myos` | `linxisa-linux-myos-run` |

每个三元组都有独立命名的工具程序（与 binutils/GCC 的命名习惯一致）：

```
<triple>-cc       编译器驱动（对标 gcc）
<triple>-cpp      预处理器（对标 cpp）
<triple>-as       汇编器（对标 gas）
<triple>-ld       静态链接器（对标 ld）
<triple>-ar       静态库工具（对标 ar）
<triple>-objdump  反汇编器（对标 objdump）
<triple>-readelf  ELF 查看器（对标 readelf）
<triple>-nm       符号表查看器（对标 nm）
<triple>-size     段大小统计（对标 size）
<triple>-run      指令集进程模拟器（对标 qemu-user）
```

---

## 2. 项目结构

```
include/            公共头文件（对象格式、目标接口、模拟器接口、C 编译器）
src/
  util.c            缓冲区、日志、文件、字符串工具
  obj.c             ELF64 可重定位目标文件读写 + ar 归档
  target.c          五种架构的注册表与汇编公共辅助
  emu_common.c      ELF 装载、客户机内存、Linux 风格系统调用
  targets/
    x86_64.c        x86-64 编码器/重定位/模拟器/反汇编器
    aarch64.c       AArch64 后端
    riscv64.c       RISC-V 后端（独立实现）
    loongarch64.c   LoongArch 后端
    linxisa.c       LinxISA v0.58 官方标量编码后端（独立实现）
  cc/
    lex.c           词法分析
    parse.c         递归下降语法分析 + AST
    emit.c          AST → 栈式 IR → 五种架构汇编文本
    main.c          mycc 驱动（-S/-c/-o/--target/多输入/自动链接）
  pp.c              mycpp 预处理器（include/宏/条件编译）
  as.c              myas 汇编器（伪指令、两段式重定位）
  ld.c              myld 静态链接器（段布局、符号解析、重定位、归档选择、-Map）
  ar.c              myar（rcs / t / tv / x）
  objdump.c / readelf.c / nm.c / size.c
  emu.c             myrun 驱动
crt/<arch>/         Scrt1.o crti.o crtbeginS.o crtendS.o crtn.o runtime.o 的汇编源
tests/              myapp.c / arith.c / ptr.c / lang_subset.c / args.c / sysio.c / perm.c
                    myrelf.x.01.c（真实 C 程序：printf/const/__func__/do-while）
lib/printf.c        printf 格式化运行时（my_vprintf）
lib/string.c        mem*/str* 函数
lib/stdlib.c        malloc/calloc/realloc/free、atoi/strtol、rand
lib/ctype.c         isdigit/isalpha/.../toupper/tolower
sysinclude/         最小 <stdio.h/string.h/stdlib.h/ctype.h/fcntl.h/sys/stat.h/...>
tests/link/         多目标/归档链接用例
tests/isa/          五架构扩展指令覆盖测试（可执行）
tests/linxisa/      LinxISA 官方标量子集执行、负向与编码探针测试
docs/isa/           每架构助记符基线（覆盖率回归）
scripts/            run-tests.sh / link-tests.sh / runtime-tests.sh / myrelf-test.sh / isa-coverage.sh
docs/               架构、语言子集、链接器、模拟器、ISA、覆盖率、myrelf 测试报告
logs/               所有工具的日志（可用 MULTIISA_LOGDIR 重定向）
build/              构建产物（bin、lib、obj、testwork）
dist/               发布包与发布测试
```

---

## 3. 与 GNU 体系的对应关系

| GNU 组件 | 本项目 | 说明 |
|---|---|---|
| cpp | `mycpp` | include、对象/函数宏、条件编译、`-I/-D/-U/-E` |
| gcc | `mycc` | C17 前端、栈式 IR、`-O1` 优化、五架构代码生成、GCC 风格驱动 |
| gas | `myas` | 每架构独立汇编语法子集，生成 ELF64 ET_REL |
| ld | `myld` | 两段 PT_LOAD 静态可执行文件、符号解析、三种私有重定位 |
| glibc 启动文件 | `crt/<arch>/*.s` | `Scrt1.o crti.o crtbeginS.o crtendS.o crtn.o`，真正的 `.init/.fini` |
| libc 最小运行时 | `runtime.o + start.o → libmyc-<arch>.a` | `__libc_start_main`、`__environ/getenv`、`puts/putchar/strlen/my_read/my_write/my_open/my_close/my_lseek/my_brk/my_fstat/my_mmap/my_munmap/my_exit` |
| binutils | `myar myobjdump myreadelf mynm mysize` | 归档、反汇编、ELF 结构、符号表、段大小 |
| qemu-user | `myrun` | 五架构进程模拟器：分页权限、初始 argc/argv、brk 堆、匿名 mmap、read/write/open/close/lseek/fstat 与 `--rootfs/--fs-ro/--fs-none` |

链接顺序（与 GNU 静态链接一致）：

```
Scrt1.o crti.o crtbeginS.o myapp.o crtendS.o crtn.o libmyc-<arch>.a
```

`mycc` 在链接模式下自动补齐这些文件；`-nostdlib` 可关闭。
运行序列为 `_start → __libc_start_main → _init → 构造函数 → main →
析构函数 → _fini → my_exit`，`envp` 通过 `__environ`/`environ` 发布，
可用 `getenv()` 查询；编译器支持 `__attribute__((constructor))` 与
`((destructor))`。详见 `docs/CRT.md`。

---

## 4. 构建与安装布局

`make` 生成：

```
build/bin/mycc myas myld myar myobjdump myreadelf mynm myrun
build/bin/<triple>-{cc,as,ld,ar,objdump,readelf,nm,run}   (符号链接)
build/lib/crt/<arch>/{Scrt1,crti,crtbeginS,crtendS,crtn,runtime}.o
build/lib/libmyc-<arch>.a
build/examples/<arch>/{myapp.i,myapp.s,myapp.o,myapp}  (预处理/汇编/目标/可执行)
```

`build/examples/<arch>/` 依次给出 `myapp.i`（预处理结果）、`myapp.s`、
`myapp.o`（即需求中的 `myapp.o`）和链接后的 ELF，便于逐阶段学习。

驱动通过 `/proc/self/exe` 定位自身目录，因此可以整体拷贝或打包安装：

```
<prefix>/bin/...
<prefix>/lib/crt/<arch>/...
<prefix>/lib/libmyc-<arch>.a
```

`make dist` 会生成 `dist/multiisa-toolchain-0.7.0.tar.gz` 并在解压后的包上
执行发布验证，生成 `docs/RELEASE_TEST.md` 与校验和；同时把发布包归档到
`releases/`（归档包不会被 `make clean` 删除）。

### 发布归档目录

`releases/` 保存各版本发布包及累计校验和，例如：

```
releases/multiisa-toolchain-0.7.0.tar.gz
releases/SHA256SUMS
```

- `make dist`：构建当前版本并归档到 `releases/`，重写 `releases/SHA256SUMS`；
- `make clean`：清理 `build/`、日志与 `dist/stage|release-test`，**保留**发布包；
- `make distclean`：额外清理 `dist/` 下的临时包与校验和，`releases/` 仍保留。

---

## 5. 日志

所有工具默认把日志写入项目根目录的 `logs/`：

- `logs/mycc-<arch>.log`：命令行、解析、IR/栈帧、生成的汇编路径
- `logs/myas-<arch>.log`：指令数、各段大小、符号/重定位数
- `logs/myld-<arch>.log`：输入对象、段布局、入口、重定位数
- `logs/emu-<arch>.log`：ELF 装载、每条 write/exit、指令数
- `logs/test-<arch>.log`：单架构端到端测试全过程
- `logs/test-suite.log`：总测试记录
- `logs/release-test.log`：发布包解压后的验证记录

可通过 `MULTIISA_LOGDIR=/path/to/logs` 重定向。

---

## 6. 测试与报告

```bash
make test
```

测试脚本对每种架构执行：

1. 检查 `Scrt1.o crti.o crtbeginS.o crtendS.o crtn.o libmyc-<arch>.a`；
2. `mycc -c -o myapp.o tests/myapp.c`；
3. `mycc -o myapp myapp.o`（自动补 crt 与运行时）；
4. `<triple>-run myapp`，校验输出与退出码；
5. `tests/arith.c`（算术/全局/循环/除法/4 参数调用/for 声明）；
6. `tests/ptr.c`（字符指针、指针加法、字节加载）；
7. `tests/globals.c`（已初始化全局变量与全局字符串指针）；
8. `tests/pp.c`（`-I`/`-D`/包含/条件编译）；
9. `tests/myapp.c` 的 `-O1` 版本（输出一致且 `.text` 不增大）；
10. `tests/bad.c` / `tests/undef.c`（前端报错与未定义符号链接失败）；
11. `tests/isa/<arch>_ext.s` 扩展指令覆盖测试（RV64IM+Zicsr+A、
    AArch64 整数扩展、x86-64 条件码/位操作、LoongArch w/d ALU 等）；
12. `tests/lang_subset.c` 编译器语言子集测试（typedef/enum、sizeof/转换、
    无符号运算、一维/多维数组、结构体/联合、指针算术、switch/goto）；
13. `tests/linxisa/all_insns.s` 对 LinxISA 官方标量子集做编码/执行/负向审计；
14. `tests/gcc_compat.c` 验证 `?:`、`static/extern`、静态局部变量、结构体
    初始化/赋值、相邻字符串拼接、`-O1` 恒等式/常量分支/强度削减与 GCC
    兼容驱动选项；
15. 用 `readelf/nm/objdump/size` 检查产物；x86-64 产物还会**原生执行**。

另外 `make coverage` 会提取每架构覆盖测试中的全部助记符，与
`docs/isa/<arch>.txt` 基线比较，执行测试并生成 `docs/ISA_COVERAGE.md`；
基线中缺失的指令会直接判定为覆盖回退。

报告：`docs/TEST_REPORT.md`、`docs/ISA_COVERAGE.md`。
<!-- ISA-COUNTS:BEGIN (generated by {scripts/docs-sync.sh}; do not edit) -->
当前结果：**5/5 架构全部通过**；覆盖测试助记符数：
x86-64 **68**、AArch64 **84**、RISC-V 64 **152**、LoongArch 64 **73**、
LinxISA **58**（官方 v0.58 32 位标量子集，`tests/linxisa/all_insns.s`）。

LinxISA 另有专门审计 `docs/LINXISA_COMPLETENESS.md`：58 个官方 v0.58
标量助记符全部汇编/执行（ALU/立即数/乘除余/比较、字节/字/双字访存、
BSTART.STD 控制流、SETRET/CALL/RET、ACRC/EBREAK）、官方编码公式抽查通过、
原始 RISC-V opcode 被拒绝（exit 125）、未知助记符被汇编器拒绝、反汇编无
未知 `.word`、编译器/CRT/运行时闭环。
<!-- ISA-COUNTS:END -->

质量门禁：`make ci` 依次执行测试、覆盖率、LinxISA 审计、负向测试，
随后由 `scripts/docs-sync.sh` 从 `build/isa/*.mnemonics` 刷新上面的计数，
最后构建并解包验证发布包。`make asan-test` 用 ASan/UBSan 重编译全部宿主
工具并跑同一套测试，报告见 `docs/SANITIZER_TEST.md`，日志保留在
`logs/asan/`。汇编器/链接器错误路径（非法寄存器、立即数越界、分支位移
溢出、未定义符号）由 `scripts/negative-tests.sh` 覆盖。

---

## 7. C 语言子集与限制

预处理支持：`#include`、对象宏、函数式宏与可变参数宏
（`#define F(a, ...)` + `__VA_ARGS__`）`#define/#undef`、
`#if/#ifdef/#ifndef/#elif/#else/#endif`、`#error/#warning`、
`#pragma once`、`__LINE__`/`__FILE__`、`-I/-D/-U/-E`。不支持 `#`/`##`。

C 语言支持：`int`/`long`/`unsigned`/`char`/`unsigned char`、`const`、
任意层级指针、一维/多维数组、结构体/联合、`typedef`、`enum`、函数与原型、
全局/局部变量、**块作用域与同名遮蔽**、`if/else`、`while/for/do-while`、
`switch/case/default`、
`goto`/标签、`break/continue`、`return`、递归、字符串字面量、`sizeof`、
强制转换、`++/--`、`__func__`、常用算术/比较/逻辑/位运算、一元 `- ! ~ & *`、
赋值表达式、三目 `?:`、`static`/`extern`/`register`/`auto`/`inline` 存储类、
`const`/`volatile`/`restrict` 限定符、静态局部变量、结构体/联合初始化列表、
结构体赋值、相邻字符串字面量拼接、全局与局部初始化（标量、数组、
`char[] = "..."`）、**函数指针**、**结构体/联合按值传参/返回**、
**指定位初始化器 `.f=` `[i]=`**、**复合字面量 `(T){...}`**、
**`<stdarg.h>` 通用可变参数函数**、**标量软浮点 `double`/`float`**。
工具链自带 `<stdio.h>`（`printf/vprintf/puts/putchar` 声明）；`printf` 调用由
编译器降低为运行时 `my_vprintf`，`vprintf` 走同一格式化实现，
支持 `%d/%s/%p/%x/%c/%%`、`%0Nd` 与 `%f`。
`-O1` 提供常量折叠、代数恒等式、`x*2^k -> x<<k`、常量分支消除、
不可达代码删除、死 push/pop 与跳转消除。

仍不支持：**向量/SIMD 扩展**、硬浮点/FPU 约定、`long double`、复数、
`long long`/`short` 独立宽度语义、位域、柔性数组、多文件原型合并等。
浮点为教学软浮点（IEEE-754 位模式 + `lib/softfloat.c`），非硬浮点。

教学简化：`int`/`long`/`unsigned` 均为 64 位，`char` 为 8 位；参数从左到右
压栈；标量局部变量以 8 字节槽保存，数组/结构体按实际大小分配。
详见 `docs/LANGUAGE.md`。

---

## 7.1 运行时基础库（libmyc）

每个架构的 `libmyc-<arch>.a` 由 `runtime.o + start.o` + 以下对象组成
（按需选择性链接）：

- **进程启动**：`__libc_start_main`（`_init → main → _fini`）、
  `__environ`/`environ`、`getenv()`；
- **string.h**：`memcpy/memmove/memset/memcmp`、`strcpy/strncpy/strcat`、
  `strcmp/strncmp`、`strchr/strrchr/strstr`、`strlen/strnlen`；
- **stdlib.h**：`malloc/calloc/realloc/free`（brk 堆、32 字节块头、
  16 字节对齐、空闲链表复用与相邻块合并、`calloc` 溢出检查、
  `realloc` 原地扩展/缩小与失败保留原块）、
  `atoi/strtol`、`abs/labs`、`rand/srand`、`exit/abort`；
- **ctype.h**：`isdigit/isalpha/isalnum/isspace/isupper/islower/isxdigit/
  ispunct/isblank/iscntrl/isgraph/isprint/toupper/tolower`；
- **stdio.h**：`printf`（`%d/%i/%u/%o/%x/%X/%p/%s/%c/%%`，`-`/`0` 标志、
  宽度、`l/h` 修饰）、`puts/putchar`；
- 系统调用包装：`my_read/my_write/my_open/my_close/my_lseek/my_brk/
  my_fstat/my_mmap/my_munmap/my_exit`；`<fcntl.h>`、`<sys/stat.h>`、
  `<sys/mman.h>` 与 `<sys/types.h>` 提供 guest 侧常量与 `struct stat`。

`make runtime-lib-test` 在五架构 × `-O0/-O1` 上验证（含 `tests/rtlib.c`
与 `tests/rtlib_heap.c` 堆分配器回归测试），报告见
`docs/RUNTIME_LIB.md`。`make crt-test` 验证启动链、`.init/.fini`、
构造/析构顺序与 `__environ`，报告见 `docs/CRT_TEST.md`。
`make myrelf2-test` 验证 `main(argc,argv,envp)`、环境向量遍历与
`printf("%p/%02d/%s")`，报告见 `docs/MYRELF2_TEST.md`。
`make myrelf3-test` 验证可变参数宏、通用变参 `my_printf`/`vprintf` 与环境
向量遍历，报告见 `docs/MYRELF3_TEST.md`。
`make myrelf4-test` 验证块作用域、八进制/`\e` 转义、扩展 ctype 与
hexdump 式指针读取，报告见 `docs/MYRELF4_TEST.md`。
`make gcc-test` 验证 `?:`、`static/extern`、静态局部变量、结构体初始化/
赋值、相邻字符串拼接、`-O1` 恒等式/常量分支/强度削减与 GCC 驱动选项，
报告见 `docs/GCC_COMPAT.md`。`make gcc-adv-test` 验证函数指针、结构体/
联合按值传参/返回、指定位初始化器、复合字面量、`<stdarg.h>` 通用变参、
标量软浮点四则/比较/转换与 `%f`，五架构 `-O0/-O1` 全通过，
报告见 `docs/GCC_ADVANCED.md`。

## 8. 重要声明

- 覆盖率目标是**基整数/内存/控制流/乘除/CSR/原子指令**的全链路闭环；
  x87/SSE/AVX、ARM FP/SVE/NEON、RISC-V/LinxISA 的 F/D/Q/V/H、LoongArch
  FP/LSX/LASX、虚拟化/调试等大型扩展不在范围内。RISC-V（riscv64）已额外实现
  LR/SC 与 AMO 原子操作、位操作（Zba/Zbb/Zbs/Zicond）、基础特权/系统指令
  （含 Zicsr）以及 C 压缩整数子集；LinxISA 仅实现官方 v0.58 32 位标量编码子集，
  未实现原子保留指令、C 压缩、位操作或特权 CSR，详见 `docs/ISA_COVERAGE.md`。
- 预处理器是教学子集：支持对象/函数宏与可变参数宏（`__VA_ARGS__`）、
  `__LINE__`/`__FILE__`，但不支持 `#`/`##` 操作符、`#include <...>` 系统头文件目录。
- 五种后端均实现**教学用指令子集**，不是完整 ISA 实现；详见
  `docs/ISA_SUBSETS.md`。
- LoongArch 编码按公开指令格式实现项目使用的子集（已与 GNU as 逐字节核对）。
- 官方 LinxISA 已有公开规范（v0.58：794 个形式，16/32/48/64 位块结构 ISA，
  见 `https://github.com/LinxISA/linx-isa/tree/main/isa`）。本项目
  `linxisa` 后端实现**官方 v0.58 32 位标量编码子集**（ALU/立即数/
  乘除余/比较、访存、BSTART.STD 控制流、SETRET/CALL/RET、ACRC/EBREAK）；
  编译器、CRT、libmyc、模拟器与反汇编器均使用官方字段布局。块/命令/
  Tile、48/64 位格式和 16 位 C 扩展未实现，差距见
  `docs/LINXISA_OFFICIAL_GAP.md`。
- 模拟器为 64 MiB 分页内存，带 `R/W/X` 权限、栈保护页、`brk` 堆与匿名
  `mmap` 窗口；提供 `read/write/open/openat/close/lseek/brk/getpid/exit/
  fstat/mmap/munmap` 系统调用，支持 `--rootfs/--fs-ro/--fs-none` 文件系统
  隔离，并传递 `argc/argv`。它不是完整的 Linux 用户态兼容层（无 MMU/信号/
  线程/非匿名 `mmap`），详见 `docs/EMULATOR.md`。
- ELF 使用私有重定位号 32/33/34；`readelf` 会按架构显示官方名字，但
  `myld` 只识别本项目的三种语义。

---

## 9. 建议的学习路线

1. 读 `docs/ARCHITECTURE.md`，理解 `.c → .s → .o → ELF → 模拟执行`。
2. 用 `-S` 观察同一段 C 在五种架构上的代码生成差异。
3. 用 `readelf -r` / `objdump` 观察重定位与机器码。
4. 修改 `src/cc/emit.c` 增加一种运算符，补全五个后端。
5. 在 `src/targets/*.c` 中增加一条指令，扩展汇编器、模拟器和测试。
6. 阅读 `tests/`，增加边界用例，运行 `make test`。

---

## 10. 许可证

本项目采用 [BSD 3-Clause License](LICENSE) 发布，版权人：taosicheng（2026）。
第三方规范引用与上游声明详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

---

## 11. 学术引用

如在教学或学术研究中使用本项目，请引用：

```bibtex
@software{taosicheng_multiisa_toolchain_2026,
  author  = {taosicheng},
  title   = {MultiISA-toolchain: A Self-Contained Educational C17 Cross-Compilation Toolchain and Simulator Suite},
  year    = {2026},
  version = {0.7.0},
  url     = {https://github.com/taosicheng27/MultiISA-toolchain},
  license = {BSD-3-Clause}
}
```
