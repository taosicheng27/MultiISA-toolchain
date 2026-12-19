# CRT 启动链（glibc/gcc 风格）

本项目用 `Scrt1.o crti.o crtbeginS.o <app>.o crtendS.o crtn.o
libmyc-<arch>.a` 实现 GNU 风格静态链接程序的启动与终止流程，包含可执行的
`.init`/`.fini` 节、`__libc_start_main`、`__environ` 以及
`__attribute__((constructor))` / `((destructor))` 支持。

## 1. 链接顺序与节布局

```
Scrt1.o  crti.o  crtbeginS.o  app.o  crtendS.o  crtn.o  libmyc-<arch>.a
```

`myld` 把所有输入的 `.text/.init/.fini/.rodata` 放入第一个 `R+X` 段，
把 `.data/.bss` 放入第二个 `R+W` 段。`.init` 与 `.fini` 是真正的可执行
节（`SHF_ALLOC|SHF_EXECINSTR`），输入片段按 4 字节对齐连续拼接；编译器
生成的构造函数调用片段会补齐为 4 的倍数，因此节内不会出现会被执行到的
零填充空隙。

| 文件 | `.init` 内容 | `.fini` 内容 |
|---|---|---|
| `crti.o` | `_init` 序言（保存 `ra/fp` 或 `rbp`） | `_fini` 序言 |
| `crtbeginS.o` | —（ABI 数据） | —（ABI 数据） |
| `app.o` | 每个 constructor 的调用 | 每个 destructor 的调用 |
| `crtendS.o` | `__crt_init_end` 标记 | `__crt_fini_end` 标记 |
| `crtn.o` | 恢复寄存器并 `ret` | 恢复寄存器并 `ret` |

## 2. 运行时序列

```
_start                (Scrt1.o)
  argc = [sp]; argv = sp+8; envp = argv + argc*8 + 8
  __libc_start_main(argc, argv, envp)          (libmyc/start.o)
      __environ = envp; environ = envp
      _init()
          crti: 序言
          app : constructor 调用（按源码顺序）
          crtn: 尾声; ret
      status = main(argc, argv, envp)
      _fini()
          crti: 序言
          app : destructor 调用（按源码顺序）
          crtn: 尾声; ret
      return status
  my_exit(status)      (libmyc/runtime.o)
```

- `main` 由运行时以 `argc/argv/envp` 三个槽调用；声明为两参数或无参数的
  `main` 仍从同一布局读取前两个参数或不读取参数。`envp` 也可通过
  `__environ`/`environ` 发布，并可用 `getenv()` 查询。
- `libmyc` 的 `exit()` 在调用 `my_exit` 之前先执行 `_fini()`，因此
  `main` 正常返回与显式 `exit()` 都会运行析构函数，且不会重复执行。
- `Scrt1` 只做栈解析和跳转；真正的启动逻辑在 C 语言实现的
  `__libc_start_main` 中，便于阅读和扩展。
- 若 `__attribute__((constructor))` 修饰的函数带参数，行为未定义；
  教学实现假定无参。

## 3. 每架构序言/尾声

| 架构 | `_init` 序言（crti） | 尾声（crtn） |
|---|---|---|
| x86-64 | `push rbp; mov rbp,rsp` | `pop rbp; ret` |
| AArch64 | `sub sp,#16; stp x29,x30,[sp]; mov x29,sp` | `ldp x29,x30,[sp]; add sp,#16; ret` |
| RISC-V 64 | `addi sp,-16; sd ra,8(sp); sd s0,0(sp); addi s0,sp,16` | `ld ra,8(sp); ld s0,0(sp); addi sp,16; ret` |
| LoongArch 64 | `addi.d sp,-16; st.d ra,sp,8; st.d fp,sp,0; addi.d fp,sp,16` | `ld.d ra,sp,8; ld.d fp,sp,0; addi.d sp,16; ret` |
| LinxISA | `subi sp,16,->sp; sdi.u ra,[sp,8]; sdi.u s0,[sp,0]; addi sp,16,->s0` | `subi s0,16,->sp; ldi.u [sp,8],->ra; ldi.u [sp,0],->s0; addi sp,16,->sp; ret` |

`crtbeginS.o` 定义 `__dso_handle` 和 `__TMC_END__`；`crtendS.o` 定义
`.init/.fini` 结束标记 `__crt_init_end` / `__crt_fini_end`。

## 4. 编译器属性

```c
__attribute__((constructor))
void early(void) { /* 在 main 之前运行 */ }

__attribute__((destructor))
void fini(void) { /* 在 main 之后运行 */ }
```

`mycc` 解析声明边界的 `__attribute__((...))`，仅识别 `constructor` 与
`destructor`，其余属性被忽略。对带此属性的函数，编译器在函数体之后向
`.init` 或 `.fini` 追加一个无参调用；x86-64 的 5 字节 `call` 后补 3 个
`nop`，使片段保持 4 字节对齐。构造函数按声明顺序执行；析构函数在同一
编译单元内按声明**逆序**写入 `.fini`，与 glibc 反向遍历 `.fini_array`
的行为一致（跨目标文件的全局逆序仍属简化）。

## 5. 验证

`make crt-test`（或 `scripts/crt-tests.sh`）在五架构上执行：

1. 编译/链接/运行 `tests/ctor.c`，断言输出严格为
   `ctor: early` → `ctor: late` → `main: g=15` → `dtor: fini2` →
   `dtor: fini`，退出码 0；
2. 检查 `ctor.o` 与可执行文件均含非空 `.init`/`.fini`；
3. 检查 `_start _init _fini __libc_start_main __environ environ main`
   等启动符号；
4. 编译/运行 `tests/environ.c`，断言 `__environ`/`getenv("MYOS")` 得到
   `MYOS=1`；
5. 编译/运行 `tests/exitdtor.c`，断言 `exit(7)` 先执行析构函数
   `exit: dtor`，再以状态 7 终止。

报告写入 `docs/CRT_TEST.md`，日志在 `logs/crt-tests.log`。
