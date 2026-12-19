// SPDX-License-Identifier: BSD-3-Clause
// crtendS.s - end-of-image markers for .init and .fini.
.section .init
.global __crt_init_end
__crt_init_end:

.section .fini
.global __crt_fini_end
__crt_fini_end:
