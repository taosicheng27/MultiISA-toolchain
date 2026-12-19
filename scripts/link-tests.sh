#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
#
# link-tests.sh - linker and binutils integration tests.
#
# Covers, for every architecture:
#   * multi-object linking
#   * archive (ar) creation and selective member extraction by symbol
#   * that unreferenced archive members are not pulled in
#   * -u forces an otherwise-unneeded member
#   * -Map records section layout and pulled/skipped members
#   * duplicate global definitions are rejected
#   * unresolved symbols are rejected
#   * ar t/tv and ar x
#
# BINDIR overrides the tool directory (used by the release verify.sh).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
BINDIR="${BINDIR:-$ROOT/build/bin}"
mkdir -p logs build/link
export MULTIISA_LOGDIR="$ROOT/logs"
LOG="$ROOT/logs/link-tests.log"
: > "$LOG"
WORK="$ROOT/build/link"
TS=$(date '+%Y-%m-%d %H:%M:%S %z')
pass=0
fail=0

ok() { pass=$((pass + 1)); echo "[PASS] $*" >>"$LOG"; }
bad() { fail=$((fail + 1)); echo "[FAIL] $*" | tee -a "$LOG"; }

echo "linker/binutils tests $TS" | tee -a "$LOG"

for arch in x86_64 aarch64 riscv64 loongarch64 linxisa; do
    AS="$BINDIR/${arch}-linux-myos-as"
    CC="$BINDIR/${arch}-linux-myos-cc"
    LD="$BINDIR/${arch}-linux-myos-ld"
    RUN="$BINDIR/${arch}-linux-myos-run"
    NM="$BINDIR/${arch}-linux-myos-nm"
    AR="$BINDIR/${arch}-linux-myos-ar"
    OBJDUMP="$BINDIR/${arch}-linux-myos-objdump"
    READELF="$BINDIR/${arch}-linux-myos-readelf"
    W="$WORK/$arch"
    rm -rf "$W"
    mkdir -p "$W"
    L="$LOG"
    ROOTLIB=$(cd "$BINDIR/.." && pwd)
    CRT="$ROOTLIB/lib/crt/$arch"
    LIBMYC="$ROOTLIB/lib/libmyc-$arch.a"
    link() { # link OUT MAP [extra args...]
        local o=$1 map=$2; shift 2
        local ma=()
        [ -n "$map" ] && ma=(-Map "$map")
        "$LD" -o "$o" "${ma[@]}" \
            "$CRT/Scrt1.o" "$CRT/crti.o" "$CRT/crtbeginS.o" \
            "$@" "$CRT/crtendS.o" "$CRT/crtn.o" "$LIBMYC"
    }

    # 1. compile all inputs
    cok=yes
    for f in main math extra dup; do
        ( cd "$W" && "$CC" -c -o "$f.o" "$ROOT/tests/link/$f.c" ) >>"$L" 2>&1 || cok=no
    done
    if [ "$cok" != yes ]; then bad "$arch: compile failed"; continue; fi
    ok "$arch: compile 4 objects"

    # 2. archive: math.o + extra.o (extra must stay unpulled)
    if ( cd "$W" && "$AR" rcs libtest.a math.o extra.o ) >>"$L" 2>&1; then
        ok "$arch: ar rcs libtest.a"
    else
        bad "$arch: ar rcs failed"; continue
    fi

    # 3. link main.o + archive, with -Map
    if link "$W/prog" "$W/map.txt" "$W/main.o" "$W/libtest.a" >>"$L" 2>&1; then
        "$RUN" "$W/prog" >>"$L" 2>&1
        rc=$?
        [ "$rc" -eq 0 ] && ok "$arch: archive link runs (exit 0)" ||
            bad "$arch: archive link exit=$rc"
    else
        bad "$arch: archive link failed"
    fi

    # 4. map must show math pulled, extra skipped
    if [ -f "$W/map.txt" ]; then
        grep -q 'math.o \[pulled\]' "$W/map.txt" &&
            ok "$arch: map marks math.o pulled" ||
            bad "$arch: map missing pulled math.o"
        grep -q 'extra.o \[skipped\]' "$W/map.txt" &&
            ok "$arch: map marks extra.o skipped" ||
            bad "$arch: map missing skipped extra.o"
        grep -q 'pub_add' "$W/map.txt" &&
            ok "$arch: map lists symbols" ||
            bad "$arch: map missing symbols"
    else
        bad "$arch: no map file"
    fi

    # 5. extra must not be in the executable
    if [ -f "$W/prog" ]; then
        if "$NM" "$W/prog" 2>>"$L" | grep -q 'extra_should_not_link'; then
            bad "$arch: unreferenced archive member was linked"
        else
            ok "$arch: unreferenced member not linked"
        fi
        "$NM" "$W/prog" 2>>"$L" | grep -q 'math_unused' &&
            ok "$arch: referenced member's symbols present" ||
            bad "$arch: math.o symbols missing"
    fi

    # 5b. binutils output quality
    "$NM" -u "$W/main.o" 2>>"$L" | grep -q 'U pub_add' &&
        ok "$arch: nm -u shows undefined symbols" ||
        bad "$arch: nm -u wrong"
    "$NM" "$W/prog" 2>>"$L" | grep -Eq '^[0-9a-f]+ T pub_add$' &&
        ok "$arch: nm classifies .text symbols as T" ||
        bad "$arch: nm type letter wrong"
    "$OBJDUMP" -t "$W/prog" 2>>"$L" | grep -q 'FUNC.*g .*\.text.*main' &&
        ok "$arch: objdump -t lists main" ||
        bad "$arch: objdump -t missing main"
    "$OBJDUMP" -d "$W/prog" 2>>"$L" | grep -q '<main>:' &&
        ok "$arch: objdump -d labels <main>" ||
        bad "$arch: objdump -d lacks symbol label"
    "$READELF" -s "$W/prog" 2>>"$L" | grep -q 'GLOBAL.*\.text.*pub_add' &&
        ok "$arch: readelf -s shows section names" ||
        bad "$arch: readelf -s wrong"
    "$READELF" -r "$W/main.o" 2>>"$L" | grep -q 'BRANCH' &&
        ok "$arch: readelf -r shows relocations" ||
        bad "$arch: readelf -r missing relocations"

    # 6. direct multi-object link
    if link "$W/prog2" "" "$W/main.o" "$W/math.o" >>"$L" 2>&1; then
        "$RUN" "$W/prog2" >>"$L" 2>&1
        [ $? -eq 0 ] && ok "$arch: direct multi-object link runs" ||
            bad "$arch: direct multi-object link wrong result"
    else
        bad "$arch: direct multi-object link failed"
    fi

    # 7. -u forces the otherwise unneeded member
    if link "$W/prog3" "$W/map3.txt" -u extra_should_not_link \
            "$W/main.o" "$W/libtest.a" >>"$L" 2>&1; then
        "$RUN" "$W/prog3" >>"$L" 2>&1
        rc=$?
        [ "$rc" -eq 0 ] && ok "$arch: -u forced link runs" ||
            bad "$arch: -u forced link exit=$rc"
        grep -q 'extra.o \[pulled\]' "$W/map3.txt" 2>/dev/null &&
            ok "$arch: -u pulls extra.o" || bad "$arch: -u did not pull extra.o"
    else
        bad "$arch: -u forced link failed"
    fi

    # 8. duplicate global definition must be rejected
    if link "$W/dupout" "" "$W/main.o" "$W/math.o" "$W/dup.o" >>"$L" 2>&1; then
        bad "$arch: duplicate symbol accepted"
    else
        ok "$arch: duplicate symbol rejected"
    fi

    # 9. unresolved symbol must be rejected
    if link "$W/undefout" "" "$W/main.o" >>"$L" 2>&1; then
        bad "$arch: unresolved symbols accepted"
    else
        ok "$arch: unresolved symbols rejected"
    fi

    # 10. ar t / tv / x
    if ( cd "$W" && "$AR" t libtest.a ) >"$W/arlist.txt" 2>>"$L"; then
        [ "$(grep -c . "$W/arlist.txt")" -ge 2 ] &&
            ok "$arch: ar t lists members" || bad "$arch: ar t wrong output"
    else
        bad "$arch: ar t failed"
    fi
    if ( cd "$W" && "$AR" tv libtest.a ) >>"$L" 2>&1; then
        ok "$arch: ar tv"
    else
        bad "$arch: ar tv failed"
    fi
    mkdir -p "$W/extract"
    if ( cd "$W" && "$AR" x libtest.a extract ) >>"$L" 2>&1 &&
       [ -f "$W/extract/math.o" ] && [ -f "$W/extract/extra.o" ]; then
        ok "$arch: ar x extracts members"
        if link "$W/progx" "" "$W/main.o" "$W/extract/math.o" >>"$L" 2>&1 &&
           "$RUN" "$W/progx" >>"$L" 2>&1; then
            ok "$arch: extracted object links and runs"
        else
            bad "$arch: extracted object link failed"
        fi
    else
        bad "$arch: ar x failed"
    fi

    # 11. relocations located in .rodata must stay in .rela.rodata
    cat > "$W/rodata.s" <<'EOF'
    .section .rodata
    .globl ro_ptr
ro_ptr:
    .quad ro_target
    .section .text
    .globl ro_target
ro_target:
EOF
    if "$AS" -o "$W/rodata.o" "$W/rodata.s" >>"$L" 2>&1; then
        "$READELF" -S "$W/rodata.o" 2>>"$L" | grep -q '\.rela\.rodata' &&
            ok "$arch: rodata relocation in .rela.rodata" ||
            bad "$arch: missing .rela.rodata section"
        "$READELF" -r "$W/rodata.o" 2>>"$L" | grep -q 'ABS64' &&
            ok "$arch: rodata relocation listed" ||
            bad "$arch: rodata relocation missing"
        "$LD" -e ro_target -o "$W/rodata.elf" "$W/rodata.o" >>"$L" 2>&1 &&
            ok "$arch: rodata relocation links" ||
            bad "$arch: rodata relocation link failed"
    else
        bad "$arch: rodata relocation assembly failed"
    fi
done

echo "linker tests: PASS=$pass FAIL=$fail" | tee -a "$LOG"
[ "$fail" -eq 0 ]
