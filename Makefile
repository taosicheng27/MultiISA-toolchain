# SPDX-License-Identifier: BSD-3-Clause
# MultiISA-toolchain cross toolchain - C17 teaching implementation
#
# Host: x86-64 Debian.  The host compiler only builds the tools; every
# generated object/executable for the five targets is produced by our own
# assembler and linker and verified by our own simulators.

VERSION    := $(shell cat VERSION 2>/dev/null || echo 0.7.0)
CC         ?= cc
# Recipes rely on bash features (pipefail, [[ ]], arrays).
SHELL      := /bin/bash
# Map the build-time absolute source path to a relative one so host tool
# binaries do not embed build-machine paths in DWARF or __FILE__.
FILEMAP    := -ffile-prefix-map=$(CURDIR)=. -ffile-prefix-map=$(CURDIR)/=./
CFLAGS     := -std=c17 -O2 -g $(FILEMAP) -Wall -Wextra -Wno-unused-parameter \
              -Wno-unused-function -MMD -MP
CPPFLAGS   := -Iinclude -DMYTOOL_VERSION=\"$(VERSION)\"
LDFLAGS    :=

# SANITIZE=1 builds the host tools with ASan/UBSan (used by asan-test).
SANITIZE   ?= 0
ifeq ($(SANITIZE),1)
CFLAGS     += -fsanitize=address,undefined -fno-sanitize-recover=all \
              -fno-omit-frame-pointer -O1
LDFLAGS    += -fsanitize=address,undefined
endif

ARCHS      := x86_64 aarch64 riscv64 loongarch64 linxisa
TRIPLES    := x86_64-linux-myos aarch64-linux-myos riscv64-linux-myos \
              loongarch64-linux-myos linxisa-linux-myos
TOOLS      := mycc mycpp myas myld myar myobjdump myreadelf mynm mysize myrun
CRT_NAMES  := Scrt1 crti crtbeginS crtendS crtn runtime

COMMON_SRCS := src/util.c src/obj.c src/target.c src/emu_common.c \
               src/targets/x86_64.c src/targets/aarch64.c \
               src/targets/riscv64.c src/targets/loongarch64.c \
               src/targets/linxisa.c
COMMON_OBJS := $(COMMON_SRCS:src/%.c=build/obj/%.o)
CC_OBJS     := build/obj/cc/lex.o build/obj/cc/parse.o build/obj/cc/emit.o

CRT_OBJS := $(foreach a,$(ARCHS),$(foreach n,$(CRT_NAMES),build/lib/crt/$(a)/$(n).o))
LIBS     := $(foreach a,$(ARCHS),build/lib/libmyc-$(a).a)

.PHONY: all tools crt wrappers examples test coverage linxisa-test \
        linxisa-gap negative-test link-test runtime-test runtime-lib-test \
        crt-test myrelf-test myrelf2-test myrelf3-test myrelf4-test \
        gcc-test gcc-adv-test \
        docs-sync ci asan-test dist distclean clean dirs

all: tools crt wrappers examples

dirs:
	@mkdir -p build/bin build/lib build/obj build/obj/cc build/obj/targets

# ---- common objects -------------------------------------------------
build/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

# ---- tool binaries --------------------------------------------------
build/bin/mycc: $(COMMON_OBJS) $(CC_OBJS) build/obj/cc/main.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/mycpp: build/obj/util.o build/obj/pp.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/myas: $(COMMON_OBJS) build/obj/as.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/myld: $(COMMON_OBJS) build/obj/ld.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/myar: build/obj/util.o build/obj/obj.o build/obj/ar.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/myobjdump: $(COMMON_OBJS) build/obj/objdump.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/myreadelf: $(COMMON_OBJS) build/obj/readelf.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/mynm: build/obj/util.o build/obj/nm.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/mysize: build/obj/util.o build/obj/size.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

build/bin/myrun: $(COMMON_OBJS) build/obj/emu.o | dirs
	$(CC) $(LDFLAGS) $^ -o $@

tools: $(addprefix build/bin/,$(TOOLS))

# ---- per-architecture tool names -----------------------------------
# x86_64-linux-myos-cc -> mycc, ...-as -> myas, ...-run -> myrun
wrappers: tools | dirs
	@set -e; \
	for tr in $(TRIPLES); do \
	  ln -sf mycc      build/bin/$$tr-cc; \
	  ln -sf mycpp     build/bin/$$tr-cpp; \
	  ln -sf myas      build/bin/$$tr-as; \
	  ln -sf myld      build/bin/$$tr-ld; \
	  ln -sf myar      build/bin/$$tr-ar; \
	  ln -sf myobjdump build/bin/$$tr-objdump; \
	  ln -sf myreadelf build/bin/$$tr-readelf; \
	  ln -sf mynm      build/bin/$$tr-nm; \
	  ln -sf mysize    build/bin/$$tr-size; \
	  ln -sf myrun     build/bin/$$tr-run; \
	done

# ---- crt objects and libmyc ----------------------------------------
define CRT_RULE
build/lib/crt/$(1)/$(2).o: crt/$(1)/$(2).s build/bin/myas
	@mkdir -p build/lib/crt/$(1)
	build/bin/myas --target=$(1) -o $$@ $$<
endef
$(foreach a,$(ARCHS),$(foreach n,$(CRT_NAMES),$(eval $(call CRT_RULE,$(a),$(n)))))

LIB_C    := start printf string stdlib ctype softfloat
define LIB_RULE
LIB_OBJS_$(1) := $(addprefix build/lib/,$(addsuffix -$(1).o,$(LIB_C)))
build/lib/%-$(1).o: lib/%.c build/bin/mycc | dirs
	build/bin/mycc --target=$(1) $(LIB_COPT) -c -o $$@ lib/$$*.c
build/lib/libmyc-$(1).a: build/lib/crt/$(1)/runtime.o $$(LIB_OBJS_$(1)) build/bin/myar
	build/bin/myar rcs $$@ build/lib/crt/$(1)/runtime.o $$(LIB_OBJS_$(1))
endef
# softfloat has many small local variables; -O1 also avoids excessive
# temporaries in the teaching back end at -O0.
build/lib/softfloat-%.o: LIB_COPT := -O1
$(foreach a,$(ARCHS),$(eval $(call LIB_RULE,$(a))))

crt: $(CRT_OBJS) $(LIBS)

# ---- worked examples: hello/fib application for every architecture --
examples: tools crt wrappers
	@set -e; mkdir -p logs build/examples; \
	for a in $(ARCHS); do \
	  mkdir -p build/examples/$$a; \
	  build/bin/$$a-linux-myos-cc -E -o build/examples/$$a/myapp.i tests/myapp.c; \
	  build/bin/$$a-linux-myos-cc -S -o build/examples/$$a/myapp.s tests/myapp.c; \
	  build/bin/$$a-linux-myos-cc -O1 -S -o build/examples/$$a/myapp-O1.s tests/myapp.c; \
	  build/bin/$$a-linux-myos-cc -c -o build/examples/$$a/myapp.o tests/myapp.c; \
	  build/bin/$$a-linux-myos-cc -o build/examples/$$a/myapp build/examples/$$a/myapp.o; \
	done; \
	echo "examples built in build/examples/<arch>/" >> logs/examples.log

# ---- tests / release ------------------------------------------------
test: all
	scripts/run-tests.sh

coverage: all
	scripts/isa-coverage.sh

linxisa-test: all
	SKIP_BUILD=1 scripts/linxisa-completeness.sh

linxisa-gap: linxisa-test
	scripts/linxisa-official-gap.sh

negative-test: all
	scripts/negative-tests.sh

link-test: all
	scripts/link-tests.sh

runtime-test: all
	scripts/runtime-tests.sh

runtime-lib-test: all
	scripts/runtime-lib-test.sh

crt-test: all
	scripts/crt-tests.sh

myrelf-test: all
	scripts/myrelf-test.sh

myrelf2-test: all
	scripts/myrelf2-test.sh

myrelf3-test: all
	scripts/myrelf3-test.sh

myrelf4-test: all
	scripts/myrelf4-test.sh

gcc-test: all
	scripts/gcc-compat-test.sh

gcc-adv-test: all
	scripts/gcc-advanced-test.sh

docs-sync:
	scripts/docs-sync.sh

# Full CI: tests + coverage + LinxISA audit + negative tests, then the
# generated docs are synced and the release package is built and verified.
ci: all
	@mkdir -p logs
	@set -e -o pipefail; \
	echo "===== CI start $$(date '+%Y-%m-%d %H:%M:%S %z') =====" | tee logs/ci.log; \
	$(MAKE) --no-print-directory test 2>&1 | tee -a logs/ci.log; \
	scripts/docs-sync.sh 2>&1 | tee -a logs/ci.log; \
	$(MAKE) --no-print-directory dist 2>&1 | tee -a logs/ci.log; \
	echo "===== CI OK =====" | tee -a logs/ci.log

# Rebuild the host tools with ASan/UBSan, run the whole suite, then
# restore a normal optimised build.  Undefined behaviour aborts.
asan-test:
	@set -e; \
	export ASAN_OPTIONS=detect_leaks=0:abort_on_error=1; \
	export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1; \
	$(MAKE) --no-print-directory clean; \
	$(MAKE) --no-print-directory SANITIZE=1 all; \
	SKIP_BUILD=1 scripts/run-tests.sh; \
	mkdir -p logs/asan; cp logs/*.log logs/asan/ 2>/dev/null || true; \
	{ echo "# Sanitizer Test Report"; echo; \
	  echo "- Generated: $$(date '+%Y-%m-%d %H:%M:%S %z')"; \
	  echo "- Flags: \`-fsanitize=address,undefined -fno-sanitize-recover=all\`"; \
	  echo "- Leak detection: disabled (short-lived CLI tools)"; \
	  echo "- Suite: \`make test\` (tests + coverage + LinxISA audit + negatives)"; \
	  echo "- Result: **PASS**"; \
	  echo; \
	  echo "Per-run logs are kept in \`logs/asan/\`."; \
	} > docs/SANITIZER_TEST.md; \
	echo "=== sanitizer suite OK, restoring normal build ==="; \
	$(MAKE) --no-print-directory clean; \
	$(MAKE) --no-print-directory SANITIZE=0 all

dist: all
	scripts/make-dist.sh

clean:
	rm -rf build/bin build/lib build/obj build/testwork build/examples build/isa \
	       build/test-results.tsv build/test-report-rows.md
	rm -f logs/*.log
	rm -rf dist/stage dist/release-test
	rm -f dist/RELEASE_TEST.md

# Remove generated archives too.  Published history lives in releases/
# and is never touched by clean/distclean.
distclean: clean
	rm -f dist/*.tar.gz dist/SHA256SUMS

-include $(shell find build/obj -name '*.d' 2>/dev/null)
