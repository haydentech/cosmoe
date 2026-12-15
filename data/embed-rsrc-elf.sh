#!/bin/sh
# Embed a binary .rsrc file in an ELF object file, in a section called
# .cosmoe_rsrc.  ResourceFile.cpp finds embedded resources by scanning section
# headers for the RS magic, so the section name is only a label.
#
# Usage: embed-rsrc-elf.sh "<cc command>" <input.rsrc> <output.o>
#
# Uses the assembler's .incbin directive so it works with GNU binutils and
# with BSD toolchains (clang/lld), which do not support "ld -r -b binary".
set -e

cc_command="$1"
input="$2"
output="$3"

printf '.section .cosmoe_rsrc,"a",@progbits\n.incbin "%s"\n.section .note.GNU-stack,"",@progbits\n' "$input" | \
	$cc_command -c -x assembler - -o "$output"
