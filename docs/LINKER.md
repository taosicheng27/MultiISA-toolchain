# 链接器与 binutils 说明

本文档描述 `myld` 的链接模型、归档成员选择、`-Map` 输出，以及
`myar/myobjdump/myreadelf/mynm/mysize` 的能力与限制。

## 1. 输入与链接顺序

```
myld [--target=ARCH] [-o out] [-e sym] [-Map file] [-u sym] inputs...
```

- `inputs` 可以是 ELF64 可重定位对象（`.o`）或 `ar` 归档（`.a`）；
  两者可任意混排。
- 命令行上的普通对象全部参与链接。
- 归档**不整体链接**：只提取满足“当前未定义符号”的成员（见下节）。
- `-e/--entry` 指定入口符号（默认 `_start`）。
- `-u sym` 强制认为 `sym` 未定义，从而从归档中拉取提供它的成员。
- `-Map file` 输出链接映射文件。
- 其他 `-L/-l/-static/-nostdlib` 形式被忽略（本项目使用显式路径）。

## 2. 段布局与地址

链接产物为静态 `ET_EXEC`，两个 `PT_LOAD`（同页拼接，无页间空洞）：

| 段 | 内容 | 权限 | 对齐 |
|---|---|---|---|
| 0 | ELF 头、程序头、`.text`、`.init`、`.fini`、`.rodata` | R+X | 4 KiB 页 |
| 1 | `.data`、`.bss` | R+W | 4 KiB 页 |

- `.text` 输入块按 16 字节对齐、`.init`/`.fini` 按 4 字节对齐、其余 8 字节对齐；
- `.bss` 为 `SHT_NOBITS`，不占文件空间；
- 载入基址由目标 `load_base` 决定（默认 `0x400000`）；
- 生成 `.symtab/.strtab/.shstrtab` 与完整 section header。

## 3. 归档成员选择

`myld` 使用“未定义符号驱动”的定点迭代：

1. 收集所有已加入对象的全局定义与外部引用；
2. 需要的符号集合 = 入口符号 + `-u` 指定符号 + 尚未解析的外部引用；
3. 扫描每个归档的未提取成员；若成员定义了需要的符号，则加入链接；
4. 重复 1–3 直到没有新成员被提取。

因此未被引用的成员不会进入产物，也不会产生符号冲突。`-Map` 会记录
每个成员是 `[pulled]` 还是 `[skipped]`。

## 4. 符号解析与重定位

- 对象内定义优先；否则在全局符号表中查找。
- 同名全局符号若地址不同则报 `duplicate global symbol`。
- 未定义符号、越界分支位移都作为错误报告并以非零码退出。
- 私有重定位类型（由 `myas` 产生）：
  - `32 ABS_INSN`：向指令序列写入绝对地址；
  - `33 ABS64`：向 8 字节数据写入绝对地址；
  - `34 BRANCH`：写入 PC 相对位移（各后端做范围检查）。
- `readelf -r` 以 `ABS_INSN/ABS64/BRANCH` 显示这些类型。

## 5. `-Map` 格式

```text
# myld link map

Entry: _start

Sections:
  .text   0x00400180 size 0x...
  .rodata 0x... size ...
  .data   0x... size ...
  .bss    0x... size ...

Inputs:
  build/link/x86_64/main.o
  build/link/x86_64/libtest.a(math.o)

Archives:
  build/link/x86_64/libtest.a
    math.o [pulled]
    extra.o [skipped]

Symbols:
  0x0000000000400180 T main
  ...
```

## 6. binutils 工具

### mynm

```
mynm [-u] [-g] file
```

- 按地址排序列出符号；
- 类型字母按所在段区分：`.text`→`T/t`、`.rodata`→`R/r`、
  `.data`→`D/d`、`.bss`→`B/b`，未定义→`U`，弱符号→`W/V`，
  common→`C`，绝对→`A`；
- `-u` 只显示未定义符号，`-g` 只显示全局/弱符号。

### myobjdump

```
myobjdump [-d] [-h] [-t] [-j section] file
```

- 默认反汇编（`-d` 可显式指定）；
- `-h` 列出 section 头；
- `-t` 列出符号表；
- `-j name` 选择反汇编的 section（默认 `.text`）；
- 反汇编在函数入口打印 `<name>:` 标签。

### myreadelf

```
myreadelf [-h] [-l] [-S] [-s] [-r] [-a] file
```

- `-h` ELF 头；`-l` 程序头；
- `-S` section 头；
- `-s` 符号表：类型（FUNC/OBJECT/SECTION/FILE）、绑定
  （LOCAL/GLOBAL/WEAK）、段名（`.text/.data/.bss/UND/ABS/COM`）；
- `-r` 重定位：偏移、Info、私有类型、符号值与名字、加数。

### myar

```
myar rcs archive.a files...
myar t|tv archive.a
myar x archive.a [dir]
```

- `rcs` 创建/重建归档（成员为 ELF 对象）；
- `t` 列出成员名，`tv` 附带大小；
- `x` 把成员提取到目录（默认当前目录）。

### mysize

输出 `.text/.rodata/.data` 字节数。

## 7. 限制

- 仅支持静态链接，无 PIE/动态链接、无链接脚本、无段 GC；
- 不实现弱符号/COMMON 合并、符号版本（构造/析构由 `.init/.fini` 与 `crti/crtn/crtbeginS/crtendS` 承载）；
- 归档无符号索引（每次线性扫描成员）；
- 私有重定位语义，不与系统 `ld`/`objcopy` 互通（ELF 结构本身标准）；
- 单一入口符号，无 `--start-group/--end-group`。

## 8. 测试

`make link-test`（等价 `scripts/link-tests.sh`）在五个架构上验证：

- 多目标链接与运行；
- 归档选择性提取、未引用成员不进入产物；
- `-u` 强制拉取成员；
- `-Map` 的 `[pulled]/[skipped]` 与符号列表；
- 重复全局符号与未定义符号被拒绝；
- `ar t/tv/x`、`nm -u`、`objdump -t/-d`、`readelf -s/-r` 的关键输出。
