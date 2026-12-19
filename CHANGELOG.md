# 变更记录

## 0.7.0（2026-12-19）

初始发布版本，提供自包含的五架构（x86-64 / AArch64 / RISC-V 64 / LoongArch 64 / LinxISA）C17 教学交叉编译工具链与进程级模拟器套件：

- **预处理器与 C17 子集前端（`mycpp` / `mycc`）**：支持 `#include`、对象/函数/可变参数宏（`__VA_ARGS__`）、条件编译、块作用域、指针/多维数组/结构体/联合、按值聚合传参与返回、函数指针、指定位初始化器、复合字面量、`<stdarg.h>` 通用变参、教学软浮点（`double`/`float`）及 `-O1` 栈式 IR 窥孔优化。
- **五架构汇编器、静态链接器与二进制工具（`myas` / `myld` / `myar` / `myobjdump` / `myreadelf` / `mynm` / `mysize`）**：支持 ELF64 `ET_REL` 目标文件生成、两段式 `PT_LOAD` 静态可执行文件布局、`.rela.text/.rela.rodata/.rela.data/.rela.init/.rela.fini` 重定位、静态库按需成员提取、`-u` 强制符号拉取与 `-Map` 链接映射输出。
- **CRT 启动链与最小运行时库（`crt/<arch>` / `libmyc-<arch>.a`）**：实现 `_start → __libc_start_main → _init → constructors → main(argc, argv, envp) → destructors → _fini` 启动/终止流程，`string/ctype/stdio(printf/vprintf)/softfloat` 以及基于 `brk` 空闲链表的 `malloc/calloc/realloc/free` 堆分配器。
- **五架构进程级指令集模拟器（`myrun`）**：64 MiB 分页权限内存（含 `.rodata` W^X 写保护与栈保护页），支持 `read/write/open/openat/close/lseek/brk/getpid/exit/fstat/mmap/munmap` 系统调用及 `--rootfs/--fs-ro/--fs-none` 文件系统访问控制；LinxISA 后端实现官方 v0.58 32 位标量编码子集。
- **质量与发布验证体系**：包含五架构端到端测试、指令覆盖率基线校验、LinxISA 官方编码审计、负向错误路径测试、ASan/UBSan 回归门禁及可重定位发布包（`make dist`）自包含验证。
