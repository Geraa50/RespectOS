CC ?= cc
WARN = -Wall -Wextra -Werror
CALC ?= $(HOME)/.local/state/respectos/bed8871a-847c-463c-86d4-30f109e6954d/calc.hype
SNAKE ?= $(HOME)/.local/state/respectos/d3b24e67-726a-420c-9d19-54f0d0d3d98a/snake.hype
M3 = build/wasm3/source
M3_SRC = $(addprefix $(M3)/m3_,$(addsuffix .c,bind code compile core deterministic env exec function info module parse validate xxh64))
M3_FLAGS = -I$(M3) -Dd_m3HasFloat=0 -Dd_m3HasExceptionHandling=0 -Dd_m3HasTypedRefs=0 -Dd_m3HasRefTypes=0 -Dd_m3HasWideArithmetic=0 -Dd_m3HasMemory64=0 -Dd_m3HasMultiMemory=0 -Dd_m3HasAtomics=0 -Dd_m3HasGasMetering=1 -Dd_m3MaxNativeStack=8192 -Dd_m3MaxFunctionStackHeight=128 -Dd_m3CodePageAlignSize=1024 -Dd_m3VerboseErrorMessages=0 -Dd_m3GuardedMemory=0 -Dd_m3MaxLinearMemoryPages=4 -ffunction-sections -fdata-sections
VM3_FLAGS = $(M3_FLAGS) -DNDEBUG
M3_OBJ = $(patsubst $(M3)/%.c,build/storage-m3/%.o,$(M3_SRC))

.PHONY: test-storage-vm
test-storage-vm: $(CALC) $(SNAKE) | build/hash build
	$(CC) -c -x assembler-with-cpp -I. -o build/storage-vm-profiles.o tests/storage_vm_profiles.S
	mkdir -p build/storage-m3
	$(MAKE) -f tests/storage_vm.mk $(M3_OBJ)
	$(CC) -Wall -Wextra -std=c11 -O2 -I. -Ibuild/hash $(VM3_FLAGS) \
		-Dvm_event=vm_event_real -Dvm_play=vm_play_real -Dvm_step=vm_step_real -Dvm_close=vm_close_real \
		-c runtime/vm.c -o build/storage-vm-real.o
	$(CC) $(WARN) -std=c11 -O2 -I. -Ibuild/hash $(M3_FLAGS) -DRESPECT_STORAGE \
		$(M3_OBJ) build/storage-vm-real.o runtime/package.c kernel/package_storage.c build/storage-vm-profiles.o \
		build/hash/sha256.c filesystem/flash.c filesystem/store.c filesystem/banks.c \
		tests/storage_vm.c -Wl,--gc-sections -o build/test-storage-vm
	build/test-storage-vm install "$(CALC)" "$(SNAKE)" build/storage-vm-banks.bin
	build/test-storage-vm open build/storage-vm-banks.bin

build/storage-m3/%.o: $(M3)/%.c tests/storage_vm.mk
	$(CC) -Wall -Wextra -Os $(VM3_FLAGS) -c $< -o $@
