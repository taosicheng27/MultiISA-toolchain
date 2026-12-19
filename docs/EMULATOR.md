# 模拟器与运行时

本文档描述 `myrun` 的地址空间、权限、初始栈、系统调用和启动运行时。
五个 ISA 共用同一套内存/系统调用框架（`src/emu_common.c`）。

## 1. 地址空间

- 物理模型：64 MiB 平坦数组，按 4 KiB 页记录权限位
  （`R`/`W`/`X`，见 `Cpu.perm`）。
- 镜像：按 ELF `PT_LOAD` 的 `p_flags` 映射页；文件内容拷入，`memsz >
  filesz` 的部分清零。
- 栈：顶部 4 KiB 为**未映射保护页**；其下 1 MiB 映射为 `R+W`，
  栈向下增长；越过 1 MiB 或触碰保护页会触发访存陷阱。初始
  `argc/argv/envp` 布局从保护页下方 4 KiB 处开始（该区域仍为映射栈），
  为 hexdump 式对 argv 区的小幅越界读取留出余量。
- 堆：`brk` 从镜像结束处页对齐开始，向栈方向增长；堆上限位于 `mmap`
  窗口下方再留 64 KiB 间隙；`brk` 扩大的页按需映射为 `R+W`。
- `mmap` 窗口：栈下方预留 4 MiB 匿名映射区（`EMU_MMAP_BASE`～`EMU_MMAP_END`，
  与栈之间 64 KiB 间隙），按 4 KiB 页分配并记录到 `Cpu.mmaps`。
- `.text/.rodata` 段为 `R+X`，`.data/.bss` 为 `R+W`；对只读页写入会
  触发 `cause=7`（store access fault）并以退出码 125 结束。

> 当前未强制 `X` 位（取指只检查 `R`），但写保护（W^X 的 W 部分）已生效。

## 2. 初始栈（Linux 风格）

```
高地址
  argv/env 字符串
  envp[ne-1] ... envp[0]
  NULL
  argv[an-1] ... argv[0]
  NULL
  argc
低地址  <- 初始 sp
```

- `argv[0]` 是程序路径，其余为 `myrun program arg1 arg2 ...` 中的参数；
- 环境当前固定为 `MYOS=1`；
- 未提供 auxv/AT_* 向量。

## 3. 启动代码（Scrt1）

五个架构的 `_start` 从初始栈读取 `argc=[sp]`、`argv=sp+8`，计算
`envp` 后调用 `__libc_start_main(argc,argv,envp)`；后者依次执行
`_init()` → `main(argc,argv,envp)` → `_fini()`，最后由 `_start` 把返回值
交给 `my_exit`。`envp` 同时通过 `__environ`/`environ` 发布，可用
`getenv()` 查询。两参数/无参数 `main` 从同一三槽布局读取各自参数。
详见 `docs/CRT.md`。

`int main(int argc, char **argv)` 可直接使用；`int main(void)` 不受影响。
LinxISA 的 `_start` 使用官方 `ldi.u/sdi.u/subi/addi/slli/add/li` 编码。

## 4. 系统调用

`myrun` 按目标 ISA 的系统调用号分派：

| 调用 | x86-64 | AArch64 | RISC-V/LinxISA | LoongArch |
|---|---|---|---|---|
| read | 0 | 63 | 63 | 63 |
| write | 1 | 64 | 64 | 64 |
| open/openat | 2 (open) | 56 (openat) | 56 (openat) | 56 (openat) |
| close | 3 | 57 | 57 | 57 |
| lseek | 8 | 62 | 62 | 62 |
| brk | 12 | 214 | 214 | 214 |
| fstat | 5 | 80 | 80 | 80 |
| getpid | 39 | 172 | 172 | 172 |
| exit | 60 | 93 | 93 | 93 |
| mmap | 9 | 222 | 222 | 222 |
| munmap | 11 | 215 | 215 | 215 |

- `write` 支持 stdout/stderr 以及由 `open` 得到的文件描述符；
- `read` 支持 stdin 与已打开文件；
- `open` 使用宿主机工作目录解析相对路径；x86-64 用 `open(path,flags,mode)`，
  其余架构用 `openat(AT_FDCWD,path,flags,mode)`；接受
  `O_RDONLY/O_WRONLY/O_RDWR` 与 `O_CREAT/O_EXCL/O_TRUNC/O_APPEND`，
  其他访问模式或未知标志位返回 `-1`；
- 文件描述符表：0/1/2 为标准流，3–31 由 `open` 分配（宿主 fd 映射），
  `close` 释放；
- `--rootfs DIR` / `--rootfs=DIR`：`DIR` 必须是已存在目录（`realpath`
  解析）；guest 绝对路径与含 `..` 组件的路径一律拒绝，其余路径拼接到
  `DIR` 下；
- `--fs-ro`：拒绝任何非只读打开、创建、截断与追加；
- `--fs-none`：拒绝所有 `open`；
- `fstat` 向 guest 写入固定 13 个 64 位小端字段：`dev, ino, mode, nlink,
  uid, gid, rdev, size, blksize, blocks, atime, mtime, ctime`；`mode` 含
  `S_IFREG/S_IFDIR/...` 类型位，`blocks` 按 512 字节向上取整；
- `mmap` 仅支持匿名私有映射：`addr=0`、`fd=-1`、`offset=0`、
  `flags=MAP_PRIVATE|MAP_ANONYMOUS`、`prot` 为 `PROT_READ/WRITE` 的非空
  子集、长度不超过 4 MiB；返回页对齐地址，内容清零，映射表最多 32 项；
- `munmap` 校验页对齐与嵌套映射范围，支持拆分区间、清除页权限并清零
  内容；重复解映射返回 `-1`，解映射后访问触发访存陷阱；
- `brk(0)` 返回当前 break；扩大时按页映射，超过堆上限或失败时返回原值；
- 未实现 `fork/exec/wait/signal/socket` 与非匿名/文件映射 `mmap` 等。

`libmyc` 提供对应包装：`my_read/my_write/my_open/my_close/my_lseek/my_brk/
my_fstat/my_mmap/my_munmap`（以及既有 `puts/putchar/strlen/my_exit`）。
guest 头文件 `sysinclude/<fcntl.h>`、`<sys/stat.h>`、`<sys/mman.h>` 提供
相应常量与 `struct stat`。

## 5. 陷阱与退出码

| 情况 | 退出码 / 记录 |
|---|---|
| 正常 `exit(n)` | `n & 0xff` |
| 访存越界/权限失败 | 125；`trap_cause` 5(load) / 7(store)，`trap_value`=地址 |
| 未实现系统调用 | 127 |
| 除零 | 136 |
| 指令数超限（50,000,000） | 124 |
| `ebreak`/`brk` 停机 | 0（本项目的停机语义） |

日志（`logs/emu-<arch>.log`）记录加载段、初始 sp、每次 `open/read/write/brk`
以及结束时的 `steps/exit/fault/cause/tval`，便于确定性复现。

## 6. 限制

- 单核、无 MMU、无地址空间隔离、无信号/线程；
- 不强制 NX；没有页错误按需加载；
- `open` 映射宿主机文件，仅实现常用 `O_*` 子集与 `--rootfs/--fs-ro/--fs-none`
  隔离，不支持 `O_NONBLOCK`、目录 fd、`openat` 非 `AT_FDCWD` 等；
- 环境变量固定、无 auxv；不支持 `argc==0`；
- 系统调用返回错误统一为 `-1`，不区分 `errno`。

## 7. 测试

`make runtime-test`（`scripts/runtime-tests.sh`）在五个架构上验证：

- `argc/argv` 正确传递（参数个数错误时返回对应值）；
- `open/read/lseek/close` 读取文件内容，以及从 stdin（fd 0）读取；
- `brk` 扩展后堆可写；
- 对 `.rodata` 写入触发 `cause=7` 且退出码 125；
- 匿名 `mmap/munmap/fstat`：零初始化、页对齐、非法参数、区间拆分、访问
  隔离与解映射后陷阱；
- `open` 标志语义：`O_RDWR|O_CREAT|O_TRUNC`、只读拒绝写、`O_EXCL`、
  `O_TRUNC`、`O_APPEND`、`lseek`、`fstat` 与非法 fd/标志；
- `--rootfs`/`--rootfs=DIR` 相对路径读写与绝对路径/`..` 逃逸拒绝，
  `--fs-ro` 拒绝写/创建/截断/追加，`--fs-none` 拒绝所有打开。
