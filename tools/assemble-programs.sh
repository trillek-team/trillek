#!/usr/bin/env bash
# Rebuilds every TR3200 program in programs/ from source with vasm, writing each image where its name says and a
# listing beside its source. Run by hand; CMake and CI never assemble. Rerunning it leaves no diff.
#
#   boot.asm        -> assets/roms/boot.ffi
#   <name>.asm      -> assets/disks/<name>.bin
#   <name>.asm      -> programs/<name>.lst  (every program)
#
# vasm is fetched, never vendored (its license allows only unmodified redistribution, non-commercial use): this clones
# the mirror at a pinned commit into build/tools/vasm and builds it as the mirror's make.rules does, from every core
# source but vobjdump.c plus the TR3200 and oldstyle modules. Needs git and a C compiler: $CC if set, else the first of
# cc, clang and gcc on the PATH. See ADR 0013 for why vasm, and the rule in programs/trillek.inc.
set -euo pipefail

VASM_REPO="https://github.com/StarWolf3000/vasm-mirror"
VASM_COMMIT="a13e7e7"

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
vasm_dir="$root/build/tools/vasm"

compiler="${CC:-}"
if [[ -z "$compiler" ]]; then
	for candidate in cc clang gcc; do
		if command -v "$candidate" >/dev/null 2>&1; then
			compiler="$candidate"
			break
		fi
	done
fi
if [[ -z "$compiler" ]]; then
	echo "assemble-programs: no C compiler: set CC, or put cc, clang or gcc on the PATH" >&2
	exit 1
fi

# Windows builds an .exe, and its C library needs neither -DUNIX (no unistd.h) nor -lm.
exe_suffix=""
unix_flags=(-DUNIX)
libs=(-lm)
if [[ "${OS:-}" == "Windows_NT" ]]; then
	exe_suffix=".exe"
	unix_flags=()
	libs=()
fi
vasm_exe="$vasm_dir/vasmtr3200_oldstyle$exe_suffix"

if [[ ! -d "$vasm_dir/.git" ]]; then
	mkdir -p "$(dirname "$vasm_dir")"
	git clone --quiet "$VASM_REPO" "$vasm_dir"
fi
if [[ "$(git -C "$vasm_dir" rev-parse --short=7 HEAD)" != "$VASM_COMMIT" ]]; then
	git -C "$vasm_dir" fetch --quiet origin
	git -C "$vasm_dir" checkout --quiet "$VASM_COMMIT"
	rm -f "$vasm_exe"
fi

if [[ ! -x "$vasm_exe" ]]; then
	echo "assemble-programs: building vasm at $VASM_COMMIT with $compiler"
	sources=()
	for source in "$vasm_dir"/*.c; do
		[[ "$(basename "$source")" == "vobjdump.c" ]] || sources+=("$source")
	done
	sources+=("$vasm_dir/cpus/tr3200/cpu.c" "$vasm_dir/syntax/oldstyle/syntax.c")
	"$compiler" -std=gnu90 -w -O1 "${unix_flags[@]}" -DOUTBIN -DOUTVOBJ -DOUTELF \
		-I"$vasm_dir" -I"$vasm_dir/cpus/tr3200" -I"$vasm_dir/syntax/oldstyle" \
		"${sources[@]}" "${libs[@]}" -o "$vasm_exe"
fi

mkdir -p "$root/assets/roms" "$root/assets/disks"
cd "$root/programs"
for source in *.asm; do
	name="${source%.asm}"
	if [[ "$name" == "boot" ]]; then
		image="$root/assets/roms/boot.ffi"
	else
		image="$root/assets/disks/$name.bin"
	fi
	"$vasm_exe" -quiet -Fbin -dotdir -I . -L "$name.lst" -o "$image" "$source"
	echo "assemble-programs: $source -> ${image#"$root"/} ($(wc -c <"$image") bytes)"
done
