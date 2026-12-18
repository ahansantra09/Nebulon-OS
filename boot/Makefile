# Nebulon boot subsystem orchestrator.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
MODULES := crypto nbm nbt ncfg nba nbi nbs nebuloader
.PHONY: all dirs libs tools files test clean list help

.DEFAULT_GOAL := all

all: dirs libs tools files

dirs:
	@mkdir -p "$(ROOT)/boot/build"

libs:
	@set -e; for m in $(MODULES); do $(MAKE) -C "$(ROOT)/boot/$$m" libs; done

tools:
	@set -e; for m in nbm nbt ncfg nba nbi nbs nebuloader; do $(MAKE) -C "$(ROOT)/boot/$$m" tools; done

files:
	@set -e; for m in nbm nbt ncfg nba nbi nbs nebuloader; do $(MAKE) -C "$(ROOT)/boot/$m" files; done

test:
	@set -e; for m in nbm nbt ncfg nba nbi nbs; do TMPDIR=/tmp $(MAKE) -C "$(ROOT)/boot/$$m" test; done

clean:
	@set -e; for m in $(MODULES); do $(MAKE) -C "$(ROOT)/boot/$$m" clean; done

list:
	@printf '%s\n' 'all dirs libs tools files test clean list help'

help: list
	@echo 'all builds unsigned boot outputs and publishes one executable per format.'
	@echo 'test runs module suites; sign/encrypt/verify are invoked in the owning module with INPUT=...'
