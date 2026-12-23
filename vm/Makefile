ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
BUILD := $(ROOT)/vm/build
BIN := $(BUILD)/tools
OBJ := $(BUILD)/obj
IMAGE := $(ROOT)/vm/Nebulon.img
STAGE := $(BUILD)/system.nxfs
NXFS := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
MKVMIMG := $(BIN)/mkvmimg
VMFS := $(BIN)/vmfs
VMCTL := $(ROOT)/vm/tools/vmctl/vmctl.sh
EFI_LBA := 2048
EFI_OFFSET := $(shell expr $(EFI_LBA) \* 512)
EFI_BYTES := 1073741824
SYS_LBA := 2099200
SYS_OFFSET := $(shell expr $(SYS_LBA) \* 512)
SYS_SECTORS := 18874368
SYS_BYTES := 9663676416
CC ?= cc
CFLAGS += -std=c17 -Wall -Wextra -Werror -O2 -D_POSIX_C_SOURCE=200809L
CPPFLAGS += -I$(ROOT)/vm/include
FUSE_CFLAGS := $(shell pkg-config --cflags fuse3 2>/dev/null) -D_FILE_OFFSET_BITS=64
FUSE_LIBS := $(shell pkg-config --libs fuse3 2>/dev/null)
LIB_SRC := $(filter-out %/vtpm.c,$(wildcard $(ROOT)/vm/src/*.c))
LIB_OBJ := $(patsubst $(ROOT)/vm/src/%.c,$(OBJ)/%.o,$(LIB_SRC))
MK_SRC := $(wildcard $(ROOT)/vm/tools/mkvmimg/src/*.c)
MK_OBJ := $(patsubst $(ROOT)/vm/tools/mkvmimg/src/%.c,$(OBJ)/mk-%.o,$(MK_SRC))
FS_SRC := $(wildcard $(ROOT)/vm/tools/vmfs/src/*.c)
FS_OBJ := $(patsubst $(ROOT)/vm/tools/vmfs/src/%.c,$(OBJ)/fs-%.o,$(FS_SRC))
.PHONY: all tools nxfs-tool image format-system deploy-efi-bootstrap deploy verify prepare tpm-start tpm-stop start stop status reset-tpm clean list test
all: tools
tools: $(MKVMIMG) $(VMFS) nxfs-tool
$(OBJ)/%.o: $(ROOT)/vm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@
$(OBJ)/mk-%.o: $(ROOT)/vm/tools/mkvmimg/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/mkvmimg/include -c $< -o $@
$(OBJ)/fs-%.o: $(ROOT)/vm/tools/vmfs/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(FUSE_CFLAGS) -I$(ROOT)/vm/tools/vmfs/include -c $< -o $@
$(MKVMIMG): $(MK_OBJ) $(LIB_OBJ)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $^ -o $@ -lcrypto
$(VMFS): $(FS_OBJ) $(LIB_OBJ)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) $^ -o $@ $(FUSE_LIBS) -lcrypto
nxfs-tool:
	$(MAKE) -C $(ROOT)/filesystems/nxfs ROOT=$(ROOT) tools

# First creation initializes both partitions. Existing disk is never reformatted.
image: tools
	@if [ -e "$(IMAGE)" ]; then echo "Existing persistent disk preserved."; else \
	  mkdir -p "$(BUILD)" "$(ROOT)/vm"; \
	  "$(MKVMIMG)" create "$(IMAGE)"; \
	  truncate -s $(SYS_BYTES) "$(STAGE)"; \
	  "$(NXFS)" format -f -l "N:" "$(STAGE)"; \
	  "$(NXFS)" populate "$(STAGE)"; \
	  dd if="$(STAGE)" of="$(IMAGE)" bs=4M oflag=seek_bytes seek=$(SYS_OFFSET) conv=notrunc,sparse status=none; \
	  sync; rm -f "$(STAGE)"; "$(MKVMIMG)" verify "$(IMAGE)"; fi

format-system: tools
	@test -f "$(IMAGE)" || { echo "Run make -C vm image first"; exit 1; }
	@"$(VMCTL)" require-stopped
	@mkdir -p "$(BUILD)"
	truncate -s $(SYS_BYTES) "$(STAGE)"
	"$(NXFS)" format -f -l "N:" "$(STAGE)"
	"$(NXFS)" populate "$(STAGE)"
	dd if="$(STAGE)" of="$(IMAGE)" bs=4M oflag=seek_bytes seek=$(SYS_OFFSET) conv=notrunc,sparse status=none
	sync; rm -f "$(STAGE)"
	"$(MKVMIMG)" verify "$(IMAGE)"

# Deploy EFI with mtools directly to the FAT32 partition. This avoids
# FUSE mount lifecycle/metadata behavior in unattended GitHub runners.
# SYSTEM is staged separately and written only within its GPT partition.
# Stage the complete non-device-bound EFI tree for the first OVMF pass.
# The signed NBA payload and detached manifest are required by Stage-1;
# device-bound Stage-2 is intentionally absent until the vTPM identity exists.
deploy-efi-bootstrap: tools
	@test -f "$(IMAGE)" || { echo "Run make -C vm image first"; exit 1; }
	@"$(VMCTL)" require-stopped
	@test -f "$(ROOT)/boot/build/mnt_efi/EFI/BOOT/BOOTX64.EFI" || { echo "Missing BOOTX64.EFI"; exit 1; }
	@test -s "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/display/logo_animation.nba" || { echo "Missing staged NBA animation"; exit 1; }
	@test -s "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/display/logo_animation.nbam" || { echo "Missing staged NBA manifest"; exit 1; }
	@test ! -e "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/nebuloader.efi" || { echo "Device-bound Stage-2 must not be staged during bootstrap"; exit 1; }
	@command -v mcopy >/dev/null || { echo "mtools (mcopy) is required"; exit 1; }
	@command -v mdir >/dev/null || { echo "mtools (mdir) is required"; exit 1; }
	@set -e; echo "Installing non-device-bound EFI bootstrap tree"; dd if="$(IMAGE)" of="$(BUILD)/efi-bootstrap.fat32" bs=4M iflag=skip_bytes,count_bytes skip=$(EFI_OFFSET) count=$(EFI_BYTES) conv=sparse status=none; mcopy -s -o -i "$(BUILD)/efi-bootstrap.fat32" "$(ROOT)/boot/build/mnt_efi/EFI" ::/; echo "Bootstrap EFI files:"; mdir -i "$(BUILD)/efi-bootstrap.fat32" ::/EFI/BOOT; mdir -i "$(BUILD)/efi-bootstrap.fat32" ::/EFI/NEBULON/display; mcopy -i "$(BUILD)/efi-bootstrap.fat32" ::/EFI/BOOT/BOOTX64.EFI "$(BUILD)/bootx64-bootstrap.readback"; cmp "$(ROOT)/boot/build/mnt_efi/EFI/BOOT/BOOTX64.EFI" "$(BUILD)/bootx64-bootstrap.readback"; mcopy -i "$(BUILD)/efi-bootstrap.fat32" ::/EFI/NEBULON/display/logo_animation.nba "$(BUILD)/nba-bootstrap.readback"; cmp "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/display/logo_animation.nba" "$(BUILD)/nba-bootstrap.readback"; mcopy -i "$(BUILD)/efi-bootstrap.fat32" ::/EFI/NEBULON/display/logo_animation.nbam "$(BUILD)/nbam-bootstrap.readback"; cmp "$(ROOT)/boot/build/mnt_efi/EFI/NEBULON/display/logo_animation.nbam" "$(BUILD)/nbam-bootstrap.readback"; rm -f "$(BUILD)/bootx64-bootstrap.readback" "$(BUILD)/nba-bootstrap.readback" "$(BUILD)/nbam-bootstrap.readback"; dd if="$(BUILD)/efi-bootstrap.fat32" of="$(IMAGE)" bs=4M oflag=seek_bytes seek=$(EFI_OFFSET) conv=notrunc,sparse status=none; sync; rm -f "$(BUILD)/efi-bootstrap.fat32"

deploy: tools
	@test -f "$(IMAGE)" || { echo "Run make -C vm image first"; exit 1; }
	@"$(VMCTL)" require-stopped
	@test -d "$(ROOT)/boot/build/mnt_efi/EFI" || { echo "Missing boot/build/mnt_efi/EFI"; exit 1; }
	@command -v mcopy >/dev/null || { echo "mtools (mcopy) is required"; exit 1; }
	@command -v mdir >/dev/null || { echo "mtools (mdir) is required"; exit 1; }
	@set -e; echo "Extracting EFI FAT32 partition"; dd if="$(IMAGE)" of="$(BUILD)/efi.fat32" bs=4M iflag=skip_bytes,count_bytes skip=$(EFI_OFFSET) count=$(EFI_BYTES) conv=sparse status=none; echo "Copying EFI staging tree"; mcopy -s -o -i "$(BUILD)/efi.fat32" "$(ROOT)/boot/build/mnt_efi/EFI" ::/; echo "EFI partition after copy:"; mdir -i "$(BUILD)/efi.fat32" ::/; mdir -i "$(BUILD)/efi.fat32" ::/EFI/BOOT; mdir -i "$(BUILD)/efi.fat32" ::/EFI/NEBULON; mcopy -i "$(BUILD)/efi.fat32" ::/EFI/BOOT/BOOTX64.EFI "$(BUILD)/bootx64.readback"; cmp "$(ROOT)/boot/build/mnt_efi/EFI/BOOT/BOOTX64.EFI" "$(BUILD)/bootx64.readback"; rm -f "$(BUILD)/bootx64.readback"; dd if="$(BUILD)/efi.fat32" of="$(IMAGE)" bs=4M oflag=seek_bytes seek=$(EFI_OFFSET) conv=notrunc,sparse status=none; sync; rm -f "$(BUILD)/efi.fat32"
	dd if="$(IMAGE)" of="$(STAGE)" bs=4M iflag=skip_bytes,count_bytes skip=$(SYS_OFFSET) count=$(SYS_BYTES) conv=sparse status=none
	"$(NXFS)" rm -f "$(STAGE)" "/Nebulon/System32/nbkrnl.nkrn" >/dev/null 2>&1 || true
	"$(NXFS)" copy-in "$(STAGE)" "$(ROOT)/kernel/file/nbkrnl/nbkrnl.nkrn.signed" "/Nebulon/System32/nbkrnl.nkrn"
	@set -e; found=0; for f in "$(ROOT)"/drivers/output/*.nbdrv; do [ -f "$$f" ] || continue; found=1; "$(NXFS)" rm -f "$(STAGE)" "/Nebulon/System32/drivers/$$(basename "$$f")" >/dev/null 2>&1 || true; "$(NXFS)" copy-in "$(STAGE)" "$$f" "/Nebulon/System32/drivers/$$(basename "$$f")"; done; [ $$found -eq 1 ] || { echo "No NBDRV files in drivers/output"; exit 1; }
	dd if="$(STAGE)" of="$(IMAGE)" bs=4M oflag=seek_bytes seek=$(SYS_OFFSET) conv=notrunc,sparse status=none
	sync; rm -f "$(STAGE)"
	"$(MKVMIMG)" verify "$(IMAGE)"

verify: tools
	"$(MKVMIMG)" verify "$(IMAGE)"
	"$(MKVMIMG)" info "$(IMAGE)"
prepare:
	"$(VMCTL)" prepare
tpm-start:
	"$(VMCTL)" tpm-start
tpm-stop:
	"$(VMCTL)" tpm-stop
start: verify
	"$(VMCTL)" start
stop:
	"$(VMCTL)" stop
status:
	"$(VMCTL)" status
reset-tpm:
	"$(VMCTL)" reset-tpm
list:
	@echo "Persistent disk: $(IMAGE) | total 10 GiB | EFI 1 GiB FAT32 | SYSTEM 9 GiB NXFS | TPM 2.0 swtpm"
TEST := $(BUILD)/tests
test: tools $(TEST)/test_vm $(TEST)/test_vmfs
	$(TEST)/test_vm
	$(TEST)/test_vmfs
$(TEST)/test_vm: $(ROOT)/vm/tests/test_vm.c $(LIB_OBJ)
	@mkdir -p $(TEST)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/mkvmimg/include -DVM_BINDIR='"$(BIN)"' $^ -o $@ -lcrypto
$(TEST)/test_vmfs: $(ROOT)/vm/tests/test_vmfs.c $(LIB_OBJ)
	@mkdir -p $(TEST)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(ROOT)/vm/tools/mkvmimg/include -DVM_BINDIR='"$(BIN)"' $^ -o $@ -lcrypto
clean:
	rm -rf "$(BUILD)"
