CROSS ?= $(HOME)/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-
ESPTOOL ?= uv run --no-project --with esptool==4.9.0 esptool.py --chip esp32s3
WARN = -Wall -Wextra -Werror
LINK = $(CROSS)gcc $(WARN) -Os -I. -mabi=call0 -ffreestanding -nostdlib -fno-builtin -Wl,-Map,$@.map -T $<

.PHONY: all test-image ram ram-t02 test-t02 test-heap
all: build/respect.bin

build:
	mkdir -p $@

test-heap: | build
	$(CC) $(WARN) -std=c11 -I. kernel/heap.c tests/heap.c -o build/test-heap
	build/test-heap

KERNEL = kernel/main.c kernel/heap.c kernel/heap.h tests/heap_probe.c hal/context.h hal/early.h shell/terminal.c shell/terminal.h shell/input.c shell/input.h graphics/console.c graphics/console.h hal/display.h
build/kernel.elf: arch/xtensa/kernel.ld arch/xtensa/start.S arch/xtensa/tick.S arch/xtensa/context.c arch/xtensa/frame.h $(KERNEL) | build
	$(LINK) -DKERNEL -DMAIN=kernel_main $(filter %.c %.S,$^) -o $@

build/kernel.rsk: build/kernel.elf tools/pack_kernel.py
	$(CROSS)objcopy -O binary -j .text -j .rodata $< build/kernel.bin
	python3 tools/pack_kernel.py build/kernel.bin $@ $$($(CROSS)objdump -h $< | awk '$$2==".text" {print $$4}') $$($(CROSS)nm $< | awk '$$3=="_start" {print $$1}')

DISPLAY = drivers/sticks3/lcd.c graphics/splash.c graphics/splash.h hal/display.h
build/boot.elf: arch/xtensa/boot.ld arch/xtensa/start.S arch/xtensa/usb.c bootloader/main.c bootloader/image.c bootloader/image.h hal/early.h bootloader/payload.S build/kernel.rsk drivers/sticks3/buttons.c $(DISPLAY)
	$(LINK) -DMAIN=boot_main $(filter %.c %.S,$^) -o $@

build/respect.bin: build/boot.elf
	$(ESPTOOL) elf2image --flash_size 8MB --flash_mode dio --flash_freq 40m -o $@ $<

test-image: build/kernel.rsk
	$(CC) $(WARN) -std=c11 -shared -fPIC bootloader/image.c -o build/image.so
	python3 -m tests.image

PORT ?= /dev/ttyACM0
ram: build/respect.bin
	uv run --no-project --with esptool==4.9.0 python tools/ram.py $(PORT)

.PHONY: ram-heap ram-lcd ram-shell test-lcd test-shell
ram-heap: RAM_FLAGS = --heap
ram-lcd: RAM_FLAGS = --heap --lcd
ram-shell: RAM_FLAGS = --heap --lcd --shell
ram-t02 ram-heap ram-lcd ram-shell: build/respect.bin
	uv run --no-project --with esptool==4.9.0 python tools/ram.py $(PORT) --t02 $(RAM_FLAGS)

test-shell: | build
	$(CC) $(WARN) -std=c11 -I. shell/terminal.c tests/terminal.c -o build/test-shell
	build/test-shell
	$(CC) $(WARN) -std=c11 -I. shell/input.c shell/terminal.c tests/input.c -o build/test-input
	build/test-input

test-lcd: | build
	$(CC) $(WARN) -std=c11 -I. graphics/splash.c tests/display.c -o build/test-lcd
	build/test-lcd
	$(CC) $(WARN) -std=c11 -I. graphics/console.c tests/console.c -o build/test-console
	build/test-console

test-t02: build/respect.bin
	$(CC) $(WARN) -std=c11 -I. $(filter %.c,$(KERNEL)) tests/switch.c -o build/test-switch
	build/test-switch
	uv run --no-project --with esptool==4.9.0 python -m tests.tick

WASM = uv run --no-project --with wasmtime==30.0.0 python
build/probe.wasm: sdk/examples/probe.c sdk/respect.h | build
	uv run --no-project --with ziglang==0.13.0 python -m ziglang cc -target wasm32-freestanding -Oz -nostdlib -Isdk $(WARN) -Wl,--no-entry,--export=app_start,--export=app_event,--export=app_stop,--max-memory=0x40000,-z,stack-size=8192 $< -o $@

build/probe.hype: build/probe.wasm tools/hype.py sdk/examples/probe.json
	$(WASM) -m tools.hype sdk/examples/probe.json $< $@

.PHONY: test-app
test-app: build/probe.hype
	$(WASM) -m tests.app
