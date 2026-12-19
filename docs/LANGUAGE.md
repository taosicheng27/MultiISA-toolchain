# mycc 支持的 C 语言子集

本文档定义 `mycc` 前端（`src/cc/lex.c`、`parse.c`、`emit.c`）接受的语言
与语义。它面向教学，不是 ISO C17 的完整实现。

`mycc` 驱动会先调用 `mycpp` 预处理 `.c` 文件，生成 `.i`，再交给编译器；
后端编译器本身仍会跳过以 `#` 开头的行（便于直接读取 `.i`）。

## 1. 词法

- 标识符：`[A-Za-z_][A-Za-z0-9_]*`
- 整数：十进制、`0` 开头的八进制或 `0x` 十六进制，可带 `u/U/l/L` 后缀（后缀被忽略）
- 字符常量：`'a'`、`'\n'`、`'\x41'`
- 字符串：`"..."`，支持 `\n \t \r \0 \\ \" \' \xHH`
- 注释：`// ...` 与 `/* ... */`
- 标点与运算符：算术、位运算、逻辑运算、关系运算及 `.`、`->`、`?:`、`~` 等；核心关键字含
  `int char long short unsigned signed void const volatile restrict static extern register auto inline struct union enum typedef switch case default if else while for do goto break continue return sizeof`

## 1.1 预处理器

`mycpp` 支持：

- `#include "file"` / `#include <file>`（`-I` 搜索目录；带引号时先查当前文件目录）
- 对象宏 `#define NAME value`、函数式宏 `#define F(a,b) ...`、
  可变参数宏 `#define F(a, ...)` / `#define F(...)`（`__VA_ARGS__`）、
  `#undef NAME`（最多 16 个参数）
- `#ifdef/#ifndef/#if/#elif/#else/#endif`，表达式支持
  `defined(NAME)`、整数、`! - + * / % + - < <= > >= == != && ||` 与括号
- `#error`、`#warning`、`#pragma once`
- 预定义 `__LINE__`（当前行号）与 `__FILE__`（当前文件名，带引号）
- 命令行 `-I/-D/-U/-E`
- 行续接（反斜杠换行）与注释移除

**不支持** `#`/`##` 与宿主机系统头文件目录。
工具链自带 `<stdio.h>`（声明 `printf/vprintf/puts/putchar`），通过
`sysinclude/` 自动搜索。

## 2. 类型

| 类型 | 大小（字节） | 说明 |
|---|---|---|
| `int` / `long` / `unsigned` / `unsigned long` | 8 | 教学简化：统一 64 位 |
| `char` | 1 | 有符号：读取时符号扩展 |
| `unsigned char` | 1 | 无符号：读取时零扩展 |
| `void` | 0 | 仅用于返回类型与 `(void)` 参数 |
| `T *` | 8 | 任意层级指针 |
| `T[N]`、`T[N][M]` | N×sizeof(T) | 多维数组，行主序 |
| `struct` / `union` | 按成员布局 | 成员按自然对齐（8 或 1） |
| `enum` | 8 | 常量表达式，值为 `int` |
| `double` / `float` | 8 | 教学软浮点：均以 64 位 IEEE-754 位模式存放 |

- `typedef` 可给任意类型起别名，包括匿名结构体。
- `sizeof` 返回对象/类型字节数（`sizeof(type)` 与 `sizeof expr`）。
- 强制转换 `(T)expr`：`char`/`unsigned char` 截断到 8 位并按符号/零扩展；
  其余 64 位类型之间为无操作；`(int)double` 截断取整，`(double)int` 转换。
- `float` 按 `double` 计算后截断存储；无 `long double`、复数、向量类型。
- 无 `long long`、`short` 独立语义（`short` 视为 `int`）。

## 3. 声明

### 3.1 全局变量

```c
int g;                       /* .bss，8 字节，零初始化 */
int x = 42;                  /* .data */
char *msg = "hello";         /* .data，.quad .Lstr0 */
int a[3] = {1, 2, 3};        /* 数组初始化 */
char s[] = "ok";             /* 推断长度 3，内联字节 */
struct P gp;                 /* .bss，按成员大小 */
```

### 3.2 结构与联合

```c
struct Pair { int a; int b; };
union Bits { int word; char bytes[8]; };
typedef struct { int x; int y; } Point;

struct Pair p;
struct Pair *q = &p;
q->a = 1;
Point pt; pt.x = 2;
```

成员访问支持 `.` 与 `->`；结构体字段可含数组和嵌套结构体。
不支持位域、匿名成员与柔性数组。

### 3.3 函数与原型

```c
int puts(char *s);
int add(int a, int b) { return a + b; }
int sum(int a[], int n) { ... }   /* 数组参数退化为指针 */
```

数组形参按指针传递。结构体/联合可按值传参（实参按 `ceil(size/8)` 个
8 字节槽压栈，`IR_PUSH_AGG` 逐字节复制）与按值返回（隐藏 sret 指针，
被调用者把聚合结果 `memcpy` 到调用者缓冲区）。函数指针可作为局部/全局
变量、函数参数、返回值与结构体成员，并通过 `f(...)` 间接调用。

### 3.4 局部变量

```c
int main(void) {
    int i;                     /* 未初始化 */
    int a[4] = {1, 2, 3};      /* 其余元素补 0 */
    char buf[8] = "hi";        /* 其余补 0 */
    Point pt;                  /* 未初始化的结构体 */
}
```

局部变量在函数入口统一分配空间：标量占 8 字节槽，数组/结构体按实际
大小（8 字节对齐）分配。符号查找按**块作用域**处理：嵌套块与兄弟块可
复用同名局部变量并就近解析，同一作用域内重复定义仍报错；C99
`for (int i = ...)` 的声明作用域限定在循环内。

## 4. 语句

```
statement := declaration
           | expression ';'
           | 'if' '(' expr ')' statement ['else' statement]
           | 'while' '(' expr ')' statement
           | 'for' '(' (declaration | expr? ';') expr? ';' expr? ')' statement
           | 'do' statement 'while' '(' expr ')' ';'
           | 'switch' '(' expr ')' statement
           | 'case' const_expr ':' statement
           | 'default' ':' statement
           | IDENT ':' statement
           | 'goto' IDENT ';'
           | 'return' expr? ';'
           | 'break' ';' | 'continue' ';' | ';'
           | compound
```

- `switch` 支持任意数量 `case`、可选 `default`、自然贯穿（fallthrough）；
  `break` 跳出最近循环或 `switch`，`continue` 跳到最近循环的继续点。
- `goto`/标签为函数级；标签可前向或后向引用。
- 每个 `case` 常量必须是编译期整数（数字、字符、枚举常量、负号、括号）。

## 5. 表达式与优先级

从低到高：

1. 赋值 `=`（右结合；左值可为变量、`*p`、`a[i]`、`s.m`、`p->m`）
2. `||`
3. `&&`
4. `|`
5. `^`
6. `&`
7. `== !=`
8. `< <= > >=`（按操作数符号选择有符号/无符号比较）
9. `<< >>`（有符号右移为算术移位，无符号为逻辑移位）
10. `+ -`（指针算术按元素大小缩放）
11. `* / %`（无符号操作数使用无符号除法/取模）
12. 一元 `+ - ! ~ * &`、前缀 `++ --`
13. 后缀 `[]`、`.`、`->`、`++ --`、函数调用、`sizeof`、强制转换、括号

`&&` 与 `||` 短路求值；比较结果为 0/1。

## 6. 语义要点

- 所有表达式求值为 64 位值；`char` 解引用按符号扩展，`unsigned char`
  按零扩展（`lb`/`lbu`、`ldrsb`/`ldrb`、`ld.b`/`ld.bu`、`movsx`/`movzx`）。
- 数组在值上下文中退化为首元素地址；`&array` 产生指向数组的指针。
- 指针 `+`/`-` 整数按元素大小缩放；指针相减得到元素个数。
- 无符号运算：`/ %` 使用 `divu/remu`、`udiv`、`div.du/mod.du`、`div`；
  比较使用无符号条件码；`>>` 使用逻辑右移。
- 函数调用约定（本项目自定义）：参数从左到右压栈；返回值放在架构
  返回寄存器；调用者清理参数；被调用者保存帧指针/返回地址。
- 未初始化的局部变量内容不确定；全局变量位于 `.bss`，按 ELF 语义清零。
- `-O1` 执行局部窥孔优化：常量折叠、代数恒等式（`x+0`、`x*1`、`x|0`
  等）、`x*2^k -> x<<k` 强度削减、常量条件分支消除、无条件跳转后的
  不可达代码删除、无用 push/pop 与跳转到下一标签消除；不做寄存器分配
  或跨基本块全局优化。

## 7. 明确不支持

- 硬浮点 / FPU 寄存器约定、`long double`、复数、**向量/SIMD 扩展**；
- `long long`/`short` 的独立宽度语义、位域、柔性数组、匿名成员；
- 多文件原型合并、链接时类型检查；
- 依赖 FPU 或向量的 `__builtin_*` 内建（软浮点辅助函数除外）。

> 说明：函数指针、结构体按值传参/返回、指定位初始化器、复合字面量、通用可变参数函数以及标量软浮点 `double`/`float` 的支持范围详见 7.2 与 7.3 节。

## 7.1 `const`、`__func__`、`++/--` 与 `printf`

- `const` 限定符可出现在类型说明与声明符中，当前被接受但忽略。
- `__func__` / `__FUNCTION__` 展开为当前函数名的字符串字面量。
- 前缀/后缀 `++ --` 支持标量左值（整型、字符、指针）；指针按元素大小步进。
- `printf` 在 `sysinclude/stdio.h` 中声明为变参原型。编译器把调用降低为
  `my_vprintf(argbase, nargs)`：参数仍在求值栈上，运行时按格式串读取
  8 字节槽。`vprintf(fmt, ap)` 与它共用同一格式化实现，可被通用变参函数
  （如 `my_printf`）调用。支持 `%d/%i/%u/%o/%x/%X/%p/%s/%c/%%`、`-`/`0` 标志、十进制
  宽度与 `l/h` 长度修饰；返回输出字符数。同时支持 `%f`（配合
  `lib/softfloat.c` 的 `my_ftoa`）与可选 `.precision`。其他变参函数
  通过 `<stdarg.h>` 的通用机制定义/调用，见 7.3。
- `libmyc` 还提供 `<string.h>`、`<stdlib.h>`（含 brk 堆 `malloc/free/realloc/calloc`，支持空闲块复用与合并）、
  `<ctype.h>`、`<stdint.h>`、`<stddef.h>`、`<stdbool.h>`、`<limits.h>`、
  `<assert.h>`、`<fcntl.h>`、`<sys/stat.h>`、`<sys/mman.h>` 的最小实现，
  详见 `docs/RUNTIME_LIB.md`。

## 7.2 GCC 兼容扩展

- **三目运算符 `?:`**：支持算术、指针与嵌套形式；只求值被选中的分支。
  结果是条件跳转后的栈值，因此 `a ? f() : g()` 的副作用只发生一次。
- **存储类**：`static` 全局/函数具有内部链接（不产生 `.global`）；
  `static` 局部变量提升为唯一符号的 `.data/.bss` 全局对象，跨调用保持；
  `extern` 声明不分配存储；`register`/`auto`/`inline` 被接受并忽略。
- **限定符**：`const`/`volatile`/`restrict` 可出现在类型说明与指针声明符中，
  当前被接受但忽略（不生成只读/易变语义）。
- **相邻字符串字面量拼接**：`"abc" "def"` 在解析阶段合并为一个字符串。
- **转义序列**：`\n \t \r \a \b \f \v \e \\ \" \' \xNN \ooo`（`\e` 为
  GNU ESC，八进制最多 3 位）。
- **结构体/联合**：支持局部与全局标量字段初始化列表，以及结构体整体赋值
  （降低为 `memcpy` 字节复制）；结构体按值传参/返回见 7.3。
- **驱动选项**：接受常见 GCC 拼写（`-std=c17 -Wall -Wextra -g -O2
  -fno-pie -no-pie -static -pipe -pthread` 等），并提供 `-dumpmachine`、
  `-dumpversion`、`-print-multiarch`。
- **-O1 优化**：代数恒等式、常量条件分支消除、`x*2^k -> x<<k`、
  不可达代码删除、无用 push/pop 与跳转消除；见 6 节。

## 7.3 函数指针、聚合传参与变参、软浮点

- **函数指针**：`int (*fp)(int,int)` 声明与 `fp(...)` 间接调用；函数名在
  值上下文退化为函数地址。支持局部/全局初始化、作为参数、返回值与结构体
  成员，全局可用符号地址初始化（`int (*gfp)(int,int) = add;`）。间接调用
  通过隐藏临时量把函数地址载入参数寄存器，调用序列与直接调用一致。
- **结构体/联合按值**：实参按 `ceil(sizeof/8)` 个槽从左到右压栈，被调用者
  用 `IR_PUSH_AGG` 逐字节取回；聚合返回值使用隐藏 sret 指针（调用者为结果
  预留局部空间并传地址），被调用者 `memcpy` 写入。结构体可作为条件表达式
  结果与复合字面量来源。
- **指定位初始化器**：`{.field = v}`、`[index] = v`，支持结构体/联合/数组，
  未指定成员按 0 补齐；全局与局部均支持。
- **复合字面量**：`(Type){...}` 生成隐藏临时对象并返回其地址，可用于
  表达式上下文（如 `((P){.x=1,.y=2}).x`）。
- **通用可变参数函数**：`<stdarg.h>` 提供 `va_list/va_start/va_arg/va_end/`
  `va_copy`。编译器为变参函数记录 `fixed_params`，定义端用 `__va_start()`
  取变参区首地址；调用端先把变参**逆序**压栈、再压定参，使变参在栈上顺序
  排列，`va_arg` 按 8 字节对齐步进。`printf` 仍保留专用快速路径。
- **标量软浮点**：`double`/`float` 以 64 位 IEEE-754 位模式存于整数寄存器；
  `lib/softfloat.c` 实现 `+ - * /`、取负、`== != < <= > >=` 比较、
  `int`↔`double` 转换与 `%f`/`%.Nf` 格式化（`my_ftoa`）。`float` 按
  `double` 计算后截断。**无硬浮点、无向量/SIMD**；相关调用降为运行时
  `__my_fadd/__my_fsub/__my_fmul/__my_fdiv/__my_i2d/__my_d2i` 等辅助函数。
- 验证：`tests/gcc_advanced.c` 与 `tests/gcc_float.c` 在五个架构
  `-O0/-O1` 全通过，见 `docs/GCC_ADVANCED.md`。

## 8. 一个完整示例

```c
typedef struct { int x; int y; } Point;

int sw(int x) {
    switch (x) {
    case 1: return 10;
    case 2: return 20;
    default: return 0;
    }
}

int main(void) {
    int a[3] = {1, 2, 3};
    Point p;
    p.x = a[0];
    p.y = sw(2);
    if (p.x + p.y != 21) return 1;
    return 0;
}
```

## 9. 诊断

语法/语义错误会给出 `文件:行号` 并终止编译。前端日志记录每个函数的
参数数、局部变量数、栈帧大小和 IR 条数，便于对照生成的汇编。
