CROSS ?= $(HOME)/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-
ESPTOOL ?= uv run --no-project --with esptool==4.9.0 esptool.py --chip esp32s3
WARN = -Wall -Wextra -Werror
LINK = $(CROSS)gcc $(WARN) -Os -I. -mabi=call0 -ffreestanding -nostdlib -fno-builtin -Wl,-Map,$@.map -T $<
STUDIO_S01 ?= 0

.PHONY: all test-image ram ram-t02 test-t02 test-heap test-store test-storage test-xtensa-storage check-layout
all: build/respect.bin

build:
	mkdir -p $@

test-heap: | build
	$(CC) $(WARN) -std=c11 -I. kernel/heap.c tests/heap.c -o build/test-heap
	build/test-heap

test-store: | build
	$(CC) $(WARN) -std=c11 -I. filesystem/flash.c filesystem/store.c tests/store.c -o build/test-store
	build/test-store
	$(CC) $(WARN) -std=c11 -I. filesystem/flash.c tests/flash_bounds.c -o build/test-flash-bounds
	build/test-flash-bounds
	$(CC) $(WARN) -std=c11 -I. filesystem/flash.c filesystem/store.c filesystem/banks.c tests/banks.c -o build/test-banks
	build/test-banks

test-storage: test-store test-xtensa-storage | hash build
	$(CC) $(WARN) -std=c11 -I. -Ibuild/hash -DRESPECT_STORAGE -Wl,-z,noexecstack tests/package_storage.c kernel/package_storage.c runtime/package.c runtime/profile.S build/hash/sha256.c filesystem/flash.c filesystem/store.c filesystem/banks.c -o build/test-storage
	build/test-storage

test-xtensa-storage: | build
	$(CC) $(WARN) -std=c11 -I. tests/xtensa_storage.c -o build/test-xtensa-storage
	build/test-xtensa-storage
	$(CC) $(WARN) -std=c11 -I. -DRESPECT_STORAGE_WRITE tests/xtensa_storage.c -o build/test-xtensa-storage-write
	build/test-xtensa-storage-write

check-layout: build/respect.bin
	test "$$(stat -c %s build/respect.bin)" -le 1048576
	$(ESPTOOL) image_info --version 2 build/respect.bin

.PHONY: test-t01-host
ifeq ($(STUDIO_S01),1)
build/respect-flash.bin test-t01-host build/boot-cardkb2.elf build/cardkb2.bin ram-cardkb2: FORCE
	@$(error STUDIO_S01=1 is RAM-only; $@ is not available)
else
build/respect-flash.bin: build/boot.elf
	$(ESPTOOL) elf2image --flash_size 8MB --flash_mode dio --flash_freq 40m -o $@ $<

test-t01-host: build/respect-flash.bin test-image
	$(CC) $(WARN) -std=c11 -I. tests/boot_layout.c -o build/boot-layout
	python3 -m tests.flash_image $(CROSS)nm
endif

ROSP_C = kernel/rosp.c kernel/studio_s01.c
ROSP_H = sdk/rosp.h kernel/rosp.h kernel/studio_s01.h
ifeq ($(STUDIO_S01),1)
ifneq ($(strip $(STORAGE_OFFSET)),)
$(error STUDIO_S01=1 requires an empty STORAGE_OFFSET)
endif
ifneq ($(filter-out 0,$(strip $(STORAGE_WRITE))),)
$(error STUDIO_S01=1 forbids STORAGE_WRITE)
endif
STUDIO_FLAGS = -DRESPECT_STUDIO_S01
STUDIO_KERNEL = $(ROSP_C) $(ROSP_H)
else ifneq ($(STUDIO_S01),0)
$(error STUDIO_S01 must be 0 or 1)
endif

.PHONY: test-rosp rosp-host
ROSP_HOST_FLAGS = $(WARN) -std=c11 -I. -DRESPECT_STUDIO_S01
ROSP_HOST_DEPS = $(ROSP_C) $(ROSP_H) shell/terminal.c shell/terminal.h shell/input.c shell/input.h Makefile
build/test-rosp: tests/rosp.c $(ROSP_HOST_DEPS) kernel/cardkb2_poll.h hal/cardkb2.h | build
	$(CC) $(ROSP_HOST_FLAGS) $(filter %.c,$^) -o $@
build/rosp-host: tests/rosp_host.c $(ROSP_HOST_DEPS) | build
	$(CC) $(ROSP_HOST_FLAGS) $(filter %.c,$^) -o $@
test-rosp: build/test-rosp build/rosp-host
	build/test-rosp
rosp-host: build/rosp-host

KERNEL = kernel/main.c kernel/heap.c kernel/heap.h tests/heap_probe.c hal/context.h hal/early.h shell/terminal.c shell/terminal.h shell/input.c shell/input.h graphics/console.c graphics/console.h graphics/grid.c graphics/grid.h hal/display.h
KERNEL_BOARD = hal/cardkb2.h drivers/sticks3/cardkb2.c kernel/cardkb2_poll.h
ifneq ($(strip $(STORAGE_OFFSET)),)
STORAGE_FLAGS = -DRESPECT_STORAGE -DRESPECT_STORAGE_OFFSET=$(STORAGE_OFFSET)
STORAGE_SRC = filesystem/store.c filesystem/banks.c filesystem/flash.c arch/xtensa/storage.c kernel/package_storage.c
KERNEL += hal/storage.h kernel/package_storage.h $(STORAGE_SRC)
endif
ifeq ($(STORAGE_WRITE),1)
# Strict contract: write-enabled builds accept only the canonical hexadecimal offset.
# In particular, an empty offset, another address, or decimal 3436544 is rejected.
ifneq ($(STORAGE_OFFSET),0x538000)
$(error STORAGE_WRITE=1 requires exactly STORAGE_OFFSET=0x538000; other formats and offsets are rejected)
endif
STORAGE_FLAGS += -DRESPECT_STORAGE_WRITE
endif
build/storage-config: FORCE | build
	@printf '%s\n' '$(STORAGE_FLAGS) $(STUDIO_FLAGS)' > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp
FORCE:
.PHONY: FORCE
build/kernel.elf: build/storage-config
build/kernel.elf: sdk/examples/calc.json sdk/examples/snake.json
build/kernel.elf: arch/xtensa/kernel.ld arch/xtensa/start.S arch/xtensa/tick.S arch/xtensa/context.c arch/xtensa/clock.c arch/xtensa/frame.h arch/xtensa/int64.c $(KERNEL) $(KERNEL_BOARD) $(STUDIO_KERNEL) build/vm.o runtime/port.c runtime/package.c runtime/package.h runtime/profile.S sdk/examples/probe.json | build hash
	$(LINK) -DKERNEL -DMAIN=kernel_main $(STORAGE_FLAGS) $(STUDIO_FLAGS) -Wl,--gc-sections -Ibuild/hash $(filter %.c %.S %.o,$^) build/hash/sha256.c -o $@

build/kernel.rsk: build/kernel.elf tools/pack_kernel.py
	$(CROSS)objcopy -O binary -j .text -j .rodata $< build/kernel.bin
	python3 tools/pack_kernel.py build/kernel.bin $@ $$($(CROSS)objdump -h $< | awk '$$2==".text" {print $$4}') $$($(CROSS)nm $< | awk '$$3=="_start" {print $$1}')

DISPLAY = drivers/sticks3/lcd.c graphics/splash.c graphics/splash.h hal/display.h
BOOT_DEPS = arch/xtensa/boot.ld arch/xtensa/start.S arch/xtensa/usb.c arch/xtensa/clock.c bootloader/main.c bootloader/image.c bootloader/image.h hal/early.h bootloader/payload.S build/kernel.rsk drivers/sticks3/buttons.c $(DISPLAY) arch/xtensa/watchdog.h
CARDKB2_POWER ?= 0
ifeq ($(CARDKB2_POWER),1)
CARDKB2_POWER_FLAG = -DCARDKB2_POWER
else ifneq ($(CARDKB2_POWER),0)
$(error CARDKB2_POWER must be 0 or 1)
endif

build/cardkb2-power-config: FORCE | build
	@printf '%s\n' '$(CARDKB2_POWER)' > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

build/boot.elf: $(BOOT_DEPS) build/cardkb2-power-config
	$(LINK) -DMAIN=boot_main $(CARDKB2_POWER_FLAG) $(STUDIO_FLAGS) $(filter %.c %.S,$^) -o $@
build/kernel.elf: arch/xtensa/watchdog.h

build/respect.bin: build/boot.elf
	$(ESPTOOL) elf2image --flash_size 8MB --flash_mode dio --flash_freq 40m -o $@ $<

ifneq ($(filter build/boot-cardkb2.elf build/cardkb2.bin ram-cardkb2,$(MAKECMDGOALS)),)
ifneq ($(strip $(STORAGE_OFFSET)),)
$(error CardKB2 diagnostics require an empty STORAGE_OFFSET)
endif
endif

ifneq ($(STUDIO_S01),1)
build/boot-cardkb2.elf: $(BOOT_DEPS)
	$(LINK) -DMAIN=boot_main -DCARDKB2_DIAG $(filter %.c %.S,$^) -o $@

build/cardkb2.bin: build/boot-cardkb2.elf
	$(ESPTOOL) elf2image --flash_size 8MB --flash_mode dio --flash_freq 40m -o $@ $<
endif

test-image: build/kernel.rsk
	$(CC) $(WARN) -std=c11 -shared -fPIC bootloader/image.c -o build/image.so
	python3 -m tests.image

PORT ?= /dev/ttyACM0
ram: build/respect.bin
	uv run --no-project --with esptool==4.9.0 python tools/ram.py $(PORT)

.PHONY: ram-cardkb2
ifneq ($(STUDIO_S01),1)
ram-cardkb2: build/cardkb2.bin
	uv run --no-project --with esptool==4.9.0 python tools/ram.py $(PORT) --cardkb2 --t02 --heap --lcd
endif

.PHONY: ram-heap ram-lcd ram-shell test-lcd test-shell test-cardkb2-bus
ram-heap: RAM_FLAGS = --heap
ram-lcd: RAM_FLAGS = --heap --lcd
ram-shell: RAM_FLAGS = --heap --lcd --shell
ram-t02 ram-heap ram-lcd ram-shell: build/respect.bin
	uv run --no-project --with esptool==4.9.0 python tools/ram.py $(PORT) --t02 $(RAM_FLAGS)

test-cardkb2-bus: | build
	$(CC) $(WARN) -std=c11 -I. tests/cardkb2_bus.c -o build/test-cardkb2-bus
	build/test-cardkb2-bus
	$(CC) $(ROSP_HOST_FLAGS) tests/cardkb2_bus.c shell/input.c shell/terminal.c -o build/test-cardkb2-bus-s01
	build/test-cardkb2-bus-s01

test-shell: test-cardkb2-bus | build
	$(CC) $(WARN) -std=c11 -I. shell/terminal.c tests/terminal.c -o build/test-shell
	build/test-shell
	$(CC) $(WARN) -std=c11 -I. shell/input.c shell/terminal.c tests/input.c -o build/test-input
	build/test-input
	$(CC) $(WARN) -std=c11 -I. shell/input.c shell/terminal.c tests/cardkb2.c -o build/test-cardkb2
	build/test-cardkb2
	$(CC) $(WARN) -std=c11 -I. shell/input.c shell/terminal.c tests/cardkb2_poll.c -o build/test-cardkb2-poll
	build/test-cardkb2-poll

test-lcd: | build
	$(CC) $(WARN) -std=c11 -I. graphics/splash.c tests/display.c -o build/test-lcd
	build/test-lcd
	$(CC) $(WARN) -std=c11 -I. graphics/console.c tests/console.c -o build/test-console
	build/test-console
	$(CC) $(WARN) -std=c11 -I. graphics/grid.c tests/grid.c -o build/test-grid
	build/test-grid

test-t02: build/respect.bin
	$(CC) $(WARN) -std=c11 -I. $(filter %.c,$(KERNEL)) tests/switch.c -o build/test-switch
	build/test-switch
	uv run --no-project --with esptool==4.9.0 python -m tests.tick

WASM = uv run --no-project --with wasmtime==30.0.0 python
build/probe.wasm: sdk/examples/probe.c sdk/respect.h sdk/studio.h | build
	uv run --no-project --with ziglang==0.13.0 python -m ziglang cc -target wasm32-freestanding -Oz -nostdlib -Isdk $(WARN) -Wl,--no-entry,--export=app_start,--export=app_event,--export=app_stop,--max-memory=0x40000,-z,stack-size=8192 $< -o $@

build/probe.hype: build/probe.wasm tools/hype.py sdk/examples/probe.json
	$(WASM) -m tools.hype sdk/examples/probe.json $< $@

build/snake.wasm: sdk/examples/snake.c sdk/respect.h sdk/studio.h | build
	uv run --no-project --with ziglang==0.13.0 python -m ziglang cc -target wasm32-freestanding -Oz -nostdlib -Isdk $(WARN) -Wl,--no-entry,--export=app_start,--export=app_event,--export=app_stop,--max-memory=0x10000,-z,stack-size=8192 $< -o $@

build/snake.hype: build/snake.wasm tools/hype.py sdk/examples/snake.json
	$(WASM) -m tools.hype sdk/examples/snake.json $< $@

STUDIO_WASM_CC ?= uv run --no-project --with ziglang==0.13.0 python -m ziglang cc
build/studio-sdk/respect.h: sdk/studio.h | build
	mkdir -p "$(@D)"
	cp $< $@

build/counter.wasm: sdk/examples/counter.c build/studio-sdk/respect.h Makefile
	$(STUDIO_WASM_CC) -target wasm32-freestanding -Oz -nostdlib -Ibuild/studio-sdk $(WARN) -Wl,--no-entry,--export=app_start,--export=app_event,--export=app_stop,--max-memory=0x10000,-z,stack-size=8192 $< -o $@

build/counter.hype: build/counter.wasm tools/hype.py
	$(WASM) -m tools.hype --studio-id counter $< $@

.PHONY: test-app
test-app: build/probe.hype
	$(WASM) -m tests.app

M3_REV = 28ecb9af6d2040e474a70f7cb7f43666740141fb
M3 = build/wasm3/source
M3_SRC = $(addprefix $(M3)/m3_,$(addsuffix .c,bind code compile core deterministic env exec function info module parse validate xxh64))
M3_FLAGS = -I$(M3) -DNDEBUG -Dd_m3HasFloat=0 -Dd_m3HasExceptionHandling=0 -Dd_m3HasTypedRefs=0 -Dd_m3HasRefTypes=0 -Dd_m3HasWideArithmetic=0 -Dd_m3HasMemory64=0 -Dd_m3HasMultiMemory=0 -Dd_m3HasAtomics=0 -Dd_m3HasGasMetering=1 -Dd_m3MaxNativeStack=8192 -Dd_m3MaxFunctionStackHeight=128 -Dd_m3CodePageAlignSize=1024 -Dd_m3VerboseErrorMessages=0 -Dd_m3GuardedMemory=0 -Dd_m3MaxLinearMemoryPages=4 -ffunction-sections -fdata-sections
.PHONY: wasm3 test-vm
wasm3: | build
	test -d build/wasm3 || (git init build/wasm3 && git -C build/wasm3 fetch --depth 1 https://github.com/wasm3/wasm3.git $(M3_REV) && git -C build/wasm3 checkout --detach FETCH_HEAD)
	test "$$(git -C build/wasm3 rev-parse HEAD)" = $(M3_REV)
	git -C build/wasm3 diff --quiet HEAD -- source

test-vm: wasm3 build/probe.wasm build/snake.hype
	$(CC) -Os -I. $(M3_FLAGS) $(M3_SRC) runtime/vm.c tests/vm.c -Wl,--gc-sections -o build/test-vm
	build/test-vm build/probe.wasm

build/vm.o: runtime/vm.c runtime/vm.h Makefile | wasm3
	$(CROSS)gcc -Os -I. -mabi=call0 -ffreestanding -fno-builtin -nostdlib -r -DM3_THREAD_LOCAL= -DM3_HAS_THREAD_LOCAL=0 $(M3_FLAGS) $(M3_SRC) runtime/vm.c -Wl,--gc-sections,-u,vm_run,-u,vm_play,-u,vm_step,-u,vm_studio -o $@

HASH_REV = cfbde48414baacf51fc7c74f275190881f037d32
.PHONY: hash
hash: | build
	test -d build/hash || (git init build/hash && git -C build/hash fetch --depth 1 https://github.com/B-Con/crypto-algorithms.git $(HASH_REV) && git -C build/hash checkout --detach FETCH_HEAD)
	test "$$(git -C build/hash rev-parse HEAD)" = $(HASH_REV)
	git -C build/hash diff --quiet HEAD -- sha256.c sha256.h

.PHONY: test-s02
build/test-s02: tests/s02.c runtime/vm.c runtime/vm.h runtime/package.c runtime/package.h runtime/profile.S runtime/port.c kernel/heap.c kernel/heap.h sdk/examples/probe.json sdk/examples/calc.json sdk/examples/snake.json Makefile | wasm3 hash
	$(CC) -Os -I. -Ibuild/hash $(M3_FLAGS) -ffreestanding -fno-builtin -Dcalloc=vm_calloc -Drealloc=vm_realloc -Dfree=vm_free $(M3_SRC) $(filter %.c %.S,$^) build/hash/sha256.c -Wl,--gc-sections,-z,noexecstack -o $@

test-s02: build/test-s02 build/counter.hype
	$(WASM) -m tests.s02
	$(if $(S02_PACKAGE),build/test-s02 check "$(S02_PACKAGE)",:)

.PHONY: send-probe check-snake check-vmem test-session
test-session: build/snake.hype
	uv run --no-project --with pyserial --with wasmtime==30.0.0 python -m unittest tests.session

check-vmem:
	uv run --no-project --with pyserial python -m tests.vmem $(PORT)

check-snake: build/snake.hype
	uv run --no-project --with pyserial python -m tests.snake $(PORT)

send-probe: build/probe.hype
	uv run --no-project --with pyserial python -m tools.send $(PORT) $<

.PHONY: check-probe
check-probe: build/probe.hype
	uv run --no-project --with pyserial --with wasmtime==30.0.0 python -m tests.transfer $(PORT)

.PHONY: server demo chat demo-chat
demo-chat:
	uv run --no-project --with pyserial --with httpx python -m tests.demo $(PORT) --chat

chat:
	uv run --no-project --with pyserial --with httpx python -m tools.chat $(PORT)

demo:
	uv run --no-project --with pyserial --with httpx python -m tests.demo $(PORT)

server:
	uv run --no-project --with llama-cpp-python==0.3.38 --index https://abetlen.github.io/llama-cpp-python/whl/cpu --with ziglang==0.13.0 --with wasmtime==30.0.0 --with fastapi --with uvicorn python -m server.api

-include server/studio.mk
