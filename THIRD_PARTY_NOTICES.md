# Third-Party Notices and References

`MultiISA-toolchain` is an independent educational C17 implementation licensed
under the [BSD 3-Clause License](LICENSE) (`Copyright (c) 2026, taosicheng`).
No source code from GCC, GNU binutils, glibc, musl, or QEMU is copied into
this repository.

This project references public instruction-set specifications and includes
derived specification metadata from the following upstream open-source project:

---

## 1. LinxISA Specification (`LinxISA/linx-isa`)

- **Upstream Repository**: <https://github.com/LinxISA/linx-isa>
- **Scope of Use in This Project**:
  - `docs/linxisa/official-v0.58-summary.json` records summary form counts and
    profile metadata derived from the upstream `isa/v0.58` catalog;
  - `src/targets/linxisa.c`, `crt/linxisa/*.s`, and `tests/linxisa/*.s`
    independently implement a 32-bit scalar teaching subset following the
    published v0.58 bit-field specifications (`opcodes/lx_32.opc`,
    `encoding/fields.json`, `registers/gpr_reg5.json`).
- **Upstream License**: BSD 3-Clause License

```text
BSD 3-Clause License

Copyright (c) 2026, Kevin Zhou

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

---

## 2. Other Public ISA Specifications Referenced

Instruction encodings and ELF relocation/machine constants for the remaining
four targets are implemented from scratch according to their publicly published
architecture manuals:

- **x86-64**: Intel 64 and IA-32 Architectures Software Developer's Manuals / System V AMD64 ABI
- **AArch64**: Arm Architecture Reference Manual for A-profile architecture (A64)
- **RISC-V 64**: The RISC-V Instruction Set Manual, Volume I: Unprivileged ISA & Privileged Architecture
- **LoongArch 64**: LoongArch Reference Manual, Volume 1: Basic Architecture
