# ================================================================
#  Top-level Makefile for Nebulon Drivers
#
#  Architecture:
#    drivers/
#    ├── nbdrv/          (base framework library - libnbdrv.a)
#    ├── drivers/        (individual driver implementations)
#    │   ├── common.mk   (shared build rules)
#    │   └── <name>/     (per-driver: src/, include/, Makefile)
#    ├── output/         (built .nbdrv files go here)
#    └── Makefile        (this file)
# ================================================================

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
DRIVERS   := $(ROOT)/drivers/drivers
OUTPUT    := $(ROOT)/drivers/output
IMG       := $(ROOT)/vm/nebulon.img
NXFS_TOOL := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF  := 2002944
DEPLOYDIR := /Nebulon/System32/drivers

# Auto-discover driver subdirectories (exclude common.mk and hidden)
DRIVER_LIST := $(filter-out common.mk,$(notdir $(wildcard $(DRIVERS)/*)))

.PHONY: all framework drivers clean install deploy list help skeleton

all: framework drivers
	@echo ""
	@echo "[DRIVERS] All drivers built -> $(OUTPUT)/"

# ---- Build nbdrv framework first ----
framework:
	@echo "[FRAMEWORK] Building nbdrv..."
	$(MAKE) -C $(ROOT)/drivers/nbdrv
	@echo "[FRAMEWORK] libnbdrv.a built"

# ---- Build all drivers, copy .nbdrv to output/ ----
drivers: framework
	@mkdir -p $(OUTPUT)
	@failed=0; \
	for dir in $(DRIVER_LIST); do \
		echo "[DRIVERS] Building $$dir..."; \
		$(MAKE) -C $(DRIVERS)/$$dir || failed=1; \
		if [ -f $(DRIVERS)/$$dir/build/$$dir.nbdrv ]; then \
			cp $(DRIVERS)/$$dir/build/$$dir.nbdrv $(OUTPUT)/; \
			echo "[DRIVERS]   -> $(OUTPUT)/$$dir.nbdrv"; \
		fi; \
	done; \
	if [ $$failed -eq 1 ]; then \
		echo "[DRIVERS] Some drivers failed"; \
		exit 1; fi
	@echo "[DRIVERS] Done ($(words $(DRIVER_LIST)) drivers)"

# ---- Create new driver skeleton ----
# Usage: make skeleton NAME=ndisk
skeleton:
ifndef NAME
	$(error Usage: make skeleton NAME=<driver_name>)
endif
	@if [ -d "$(DRIVERS)/$(NAME)" ]; then \
		echo "Error: $(DRIVERS)/$(NAME) already exists"; exit 1; fi
	@echo "[SKELETON] Creating driver: $(NAME)"
	@mkdir -p $(DRIVERS)/$(NAME)/src
	@mkdir -p $(DRIVERS)/$(NAME)/include/$(NAME)
	@mkdir -p $(DRIVERS)/$(NAME)/tests
	@echo 'include ../common.mk' > $(DRIVERS)/$(NAME)/Makefile
	@echo '/* $(NAME) driver */' > $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '#include <nbdrv.h>' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo 'NB_STATUS $(NAME)_init(void) {' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '    return NB_STATUS_SUCCESS;' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '}' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo 'void $(NAME)_fini(void) {' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@echo '}' >> $(DRIVERS)/$(NAME)/src/$(NAME)_driver.c
	@touch $(DRIVERS)/$(NAME)/include/$(NAME)/$(NAME).h
	@echo "[SKELETON] Created: $(DRIVERS)/$(NAME)/"
	@echo "  src/$(NAME)_driver.c"
	@echo "  include/$(NAME)/$(NAME).h"
	@echo "  Makefile"
	@echo ""
	@echo "Build with: make drivers"

# ---- Deploy all .nbdrv files ----
install: all
	@echo "[DEPLOY] Deploying to $(DEPLOYDIR)..."
	@if [ ! -f "$(IMG)" ]; then echo "Error: $(IMG) not found"; exit 1; fi
	@if [ ! -f "$(NXFS_TOOL)" ]; then echo "Error: $(NXFS_TOOL) not found"; exit 1; fi
	@for f in $(OUTPUT)/*.nbdrv; do \
		if [ -f "$$f" ]; then \
			name=$$(basename $$f); \
			$(NXFS_TOOL) copy-in "$(IMG)" "$$f" "$(DEPLOYDIR)/$$name" "$(NXFS_OFF)"; \
			echo "  Installed: $$name"; \
		fi; \
	done
	@echo "[DEPLOY] Done"

deploy: install

# ---- Clean all ----
clean:
	$(MAKE) -C $(ROOT)/drivers/nbdrv clean
	@for dir in $(DRIVER_LIST); do \
		$(MAKE) -C $(DRIVERS)/$$dir clean 2>/dev/null || true; \
	done
	rm -rf $(OUTPUT)
	@echo "[CLEAN] Done"

# ---- List discovered drivers ----
list:
	@echo "Drivers:"
	@for dir in $(DRIVER_LIST); do echo "  $$dir"; done

# ---- Help ----
help:
	@echo "Nebulon Driver Build System"
	@echo ""
	@echo "Targets:"
	@echo "  all              Build framework + all drivers -> output/"
	@echo "  framework        Build nbdrv base library only"
	@echo "  drivers          Build all driver .nbdrv binaries"
	@echo "  skeleton NAME=X  Create new driver skeleton"
	@echo "  install/deploy   Deploy drivers to disk image"
	@echo "  clean            Clean all build artifacts"
	@echo "  list             List discovered drivers"
	@echo ""
	@echo "Adding a new driver:"
	@echo "  make skeleton NAME=ndisk"
	@echo "  # Edit src/ndisk_driver.c"
	@echo "  make drivers"
