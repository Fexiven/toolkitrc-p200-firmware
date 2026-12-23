# Run inside `nix develop`. Output: build/p200-open.raw for `p200.py update`,
# build/p200-open.upga for the bootloader
SRC = $(wildcard *.c)
CC = arm-none-eabi-gcc
CFLAGS = -mcpu=cortex-m3 -mthumb -Os -g -std=c11 -ffreestanding -fno-common \
         -ffunction-sections -fdata-sections -Wall -Wextra -Werror
LDFLAGS = -nostdlib -Wl,--gc-sections -Wl,--build-id=none -T link.ld

build/p200-open.upga: build/p200-open.bin ../tools/upga.py
	python3 ../tools/upga.py pack $< $@
build/p200-open.bin: build/p200-open.elf
	arm-none-eabi-objcopy -O binary $< $@
	cp $@ build/p200-open.raw
	# padded to the length of the official image
	python3 -c "p='$@';d=open(p,'rb').read();assert len(d)<=69908;open(p,'wb').write(d.ljust(69908,b'\xff'))"
build/p200-open.elf: $(SRC) $(wildcard *.h) link.ld Makefile
	mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRC) -lgcc -o $@
	arm-none-eabi-size $@
test: build/p200-open.upga
	python3 ../tests/emulate.py build/p200-open.elf build/p200-open.bin
clean:
	rm -rf build
.PHONY: test clean
