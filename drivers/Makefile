# ================================================================
#  Top-level Makefile for Nebulon Drivers
#
#  Dynamically enumerates all subdirectories under drivers/drivers/
#  and builds each one into a .nbdrv binary.
#
#  Architecture:
#    drivers/
#    ├── nbdrv/          (base framework library - libnbdrv.a)
#    ├── drivers/        (individual driver implementations)
#    │   ├── nxfs/       (NXFS filesystem driver -> nxfs.nbdrv)
#    │   ├── nlog/       (NLOG logging driver   -> nlog.nbdrv)
#    │   └── ...         (future drivers)
#    └── Makefile        (this file)
# ================================================================

ROOT      := /home/ahansantra09/Nebulon-OS
DRIVERS   := $(ROOT)/drivers/drivers
IMG       := $(ROOT)/vm/nebulon.img
NXFS_TOOL := $(ROOT)/filesystems/nxfs/build/bin/nxfs_tool
NXFS_OFF  := 2002944
DEPLOYDIR := /N/Windows/System32/drivers

# ANSI Colors
RED    := \033[0;31m
GREEN  := \033[0;32m
YELLOW := \033[1;33m
BLUE   := \033[0;34m
NC     := \033[0m

# Auto-discover driver subdirectories under drivers/drivers/
DRIVER_LIST := $(filter-out common.mk,$(notdir $(wildcard $(DRIVERS)/*)))

.PHONY: all framework drivers clean install help list

all: framework drivers
	@echo ""
	@echo -e "$(GREEN)[DRIVERS] All drivers built successfully$(NC)"
	@echo -e "$(BLUE)  Framework: libnbdrv.a$(NC)"
	@for d in $(DRIVER_LIST); do \
		echo -e "$(BLUE)  Driver:    $$d.nbdrv$(NC)"; \
	done

# ---- Build nbdrv framework first ----
framework:
	@echo -e "$(BLUE)[FRAMEWORK] Building nbdrv framework...$(NC)"
	$(MAKE) -C $(ROOT)/drivers/nbdrv
	@echo -e "$(GREEN)[FRAMEWORK] libnbdrv.a built$(NC)"

# ---- Build all drivers dynamically ----
drivers: framework
	@echo -e "$(BLUE)[DRIVERS] Building all drivers...$(NC)"
	@failed=0; \
	for dir in $(DRIVER_LIST); do \
		echo -e "$(BLUE)[DRIVERS] Building $$dir...$(NC)"; \
		$(MAKE) -C $(DRIVERS)/$$dir || failed=1; \
	done; \
	if [ $$failed -eq 1 ]; then \
		echo -e "$(RED)[DRIVERS] Some drivers failed to build$(NC)"; \
		exit 1; \
	fi
	@echo -e "$(GREEN)[DRIVERS] All drivers built$(NC)"

# ---- Deploy all .nbdrv files via nxfs_tool ----
install: all
	@echo -e "$(BLUE)[DEPLOY] Deploying drivers to $(DEPLOYDIR)...$(NC)"
	@if [ ! -f "$(IMG)" ]; then \
		echo -e "$(RED)  Error: $(IMG) not found$(NC)"; exit 1; fi
	@if [ ! -f "$(NXFS_TOOL)" ]; then \
		echo -e "$(RED)  Error: $(NXFS_TOOL) not found$(NC)"; exit 1; fi
	@for dir in $(DRIVER_LIST); do \
		if [ -f $(DRIVERS)/$$dir/build/$$dir.nbdrv ]; then \
			$(NXFS_TOOL) copy-in "$(IMG)" \
				"$(DRIVERS)/$$dir/build/$$dir.nbdrv" \
				"$(DEPLOYDIR)/$$dir.nbdrv" "$(NXFS_OFF)"; \
			echo -e "$(GREEN)  Installed: $$dir.nbdrv$(NC)"; \
		fi; \
	done
	@echo -e "$(GREEN)[DEPLOY] All drivers deployed$(NC)"

# ---- Clean all ----
clean:
	@echo -e "$(YELLOW)[CLEAN] Cleaning all...$(NC)"
	$(MAKE) -C $(ROOT)/drivers/nbdrv clean
	@for dir in $(DRIVER_LIST); do \
		$(MAKE) -C $(DRIVERS)/$$dir clean 2>/dev/null || true; \
	done
	@echo -e "$(GREEN)[CLEAN] Done$(NC)"

# ---- List discovered drivers ----
list:
	@echo "Discovered drivers:"
	@echo "  Framework: nbdrv"
	@for dir in $(DRIVER_LIST); do \
		echo "  Driver:    $$dir"; \
	done

# ---- Help ----
help:
	@echo "Nebulon Driver Build System"
	@echo ""
	@echo "Targets:"
	@echo "  all        - Build framework + all drivers"
	@echo "  framework  - Build nbdrv base library only"
	@echo "  drivers    - Build all driver .nbdrv binaries"
	@echo "  install    - Build and deploy via nxfs_tool to N:/Windows/System32/drivers/"
	@echo "  clean      - Clean all build artifacts"
	@echo "  list       - List discovered driver directories"
	@echo "  help       - Show this help"
	@echo ""
	@echo "To add a new driver:"
	@echo "  1. Create drivers/drivers/<name>/"
	@echo "  2. Add src/, include/<name>/, Makefile"
	@echo "  3. Makefile should produce <name>.nbdrv"
	@echo "  4. Run 'make' from drivers/ - it auto-discovers"
