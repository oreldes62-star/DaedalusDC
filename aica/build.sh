#!/bin/sh
# Compile le programme de la puce sonore (ARM7) et l'inclut en C : aica_fw.c
# frontend/scherzo_snd_stream.cpp le charge a la place de celui de KallistiOS (meme interface, voix en plus).
cd "$(dirname "$0")" || exit 1
P=${ARM_PREFIX:-arm-none-eabi-}; O=/tmp/aica_fw; mkdir -p $O
# L'ARM7DI est un ARMv3 : ni bx, ni acces 16 bits, ni produit 64 bits. gcc recent ne le connait plus :
# on compile en ARMv4 sans types 16 bits, et l'assembleur en ARMv3 refuse tout ce que la puce n'a pas.
F="-march=armv4 -marm -O2 -fno-builtin -fomit-frame-pointer -ffreestanding -fno-strict-aliasing -fno-store-merging -fno-tree-vectorize -fno-tree-loop-distribute-patterns -Wall"
${P}as -march=armv3 -o $O/crt0.o crt0.s || exit 1
for f in main aica voices; do
	${P}gcc $F -I. -S $f.c -o $O/$f.s || exit 1
	sed -i '/\.arch/d;/\.cpu/d;/eabi_attribute/d' $O/$f.s
	${P}as -march=armv3 -o $O/$f.o $O/$f.s || exit 1
done
${P}ld -Ttext 0 -N --build-id=none -e reset -o $O/prog.elf $O/crt0.o $O/main.o $O/aica.o $O/voices.o || exit 1
${P}objcopy -O binary $O/prog.elf $O/prog.bin; ${P}size $O/prog.elf
python3 - "$O/prog.bin" <<'P'
import sys
b=open(sys.argv[1],'rb').read(); b+=b'\0'*(-len(b)%32)
o=open('aica_fw.c','w'); o.write('/* Genere par aica/build.sh : ne pas modifier */\nconst int hv_fw_size = %d;\nconst unsigned char __attribute__((aligned(32))) hv_fw_data[] = {\n'%len(b))
for i in range(0,len(b),16): o.write('\t'+', '.join('0x%02x'%x for x in b[i:i+16])+',\n')
o.write('};\n')
P
