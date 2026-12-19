# 贡献指南

## 项目边界

- 纯 C17 实现，零第三方运行时库依赖；
- 以可读性与教学演示优先，保持自包含的交叉编译工具链与模拟器套件定位；
- 新增源码须带 `SPDX-License-Identifier: BSD-3-Clause` 文件头。

## 如何扩展一条新指令

1. 在 `src/targets/<arch>.c` 中实现编码、反汇编与模拟执行；
2. 在 `tests/isa/` 中新增或更新可执行测试；
3. 运行 `scripts/isa-coverage.sh --update` 更新指令覆盖基线；
4. 运行 `scripts/docs-sync.sh` 同步覆盖率与测试报告。

## 提交 PR 前必跑门禁

- 零警告构建（`-Wall -Wextra -Werror`）；
- `LC_ALL=C make ci` 与 `make linxisa-gap` 全绿；
- `make asan-test` 全绿；
- 严禁提交构建产物、宿主机绝对路径或他人机器环境快照；
- 新增源码须带 `SPDX-License-Identifier: BSD-3-Clause` 文件头。
