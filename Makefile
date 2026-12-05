# =============================================================================
# qpwgraph — local development (CMake remains the build system)
# =============================================================================

.DEFAULT_GOAL := build
.NOTPARALLEL:

DIST ?= release
JOBS ?= 4
CMAKE ?= cmake
CTEST ?= ctest
CMAKE_ARGS ?=
ARGS ?=
PW_REMOTE ?= pipewire-0
PYTHON ?= python3
PACKAGE_RELEASE ?= 1

PACK_GOALS := pack pack-deb pack-rpm pack-arch package package-deb package-rpm package-arch install isntall
override PACK_FORMAT := $(if $(filter deb rpm arch,$(DIST)),$(DIST),auto)

ifeq ($(DIST),release)
BUILD_TYPE := Release
else ifeq ($(DIST),debug)
BUILD_TYPE := Debug
else ifneq ($(filter auto deb rpm arch,$(DIST)),)
ifneq ($(filter-out $(PACK_GOALS) help,$(if $(MAKECMDGOALS),$(MAKECMDGOALS),build)),)
$(error DIST='$(DIST)' selects a package format; use DIST=release or debug for development commands)
endif
BUILD_TYPE := Release
else
$(error Unsupported DIST '$(DIST)'; use release/debug for development or auto/deb/rpm/arch for packaging)
endif

override PROJECT_DIR := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
override LOCAL_DIR := $(PROJECT_DIR)/local-test
override BUILD_DIR := $(LOCAL_DIR)/build/$(DIST)
override CONFIG_DIR := $(LOCAL_DIR)/config

.PHONY: all build configure run test clean reset-settings help $(PACK_GOALS)

# --- Configure and compile ----------------------------------------------------

all: build

configure:
	$(CMAKE) -S "$(PROJECT_DIR)" -B "$(BUILD_DIR)" \
		-DCMAKE_BUILD_TYPE=$(BUILD_TYPE) -DBUILD_TESTING=ON $(CMAKE_ARGS)

build: configure
	$(CMAKE) --build "$(BUILD_DIR)" --parallel $(JOBS)

# --- Run and verify ----------------------------------------------------------

run: build
	@mkdir -p "$(CONFIG_DIR)"
	env XDG_CONFIG_HOME="$(CONFIG_DIR)" "$(BUILD_DIR)/src/qpwgraph" \
		--remote "$(PW_REMOTE)" --deactivated --nonexclusive $(ARGS)

test: build
	$(CTEST) --test-dir "$(BUILD_DIR)" --output-on-failure
	$(PYTHON) "$(PROJECT_DIR)/tests/packaging_test.py"

# --- Native distribution packages --------------------------------------------

pack:
	$(PYTHON) "$(PROJECT_DIR)/packaging/package.py" package --format "$(PACK_FORMAT)" --jobs "$(JOBS)" --release "$(PACKAGE_RELEASE)"

pack-deb pack-rpm pack-arch:
	$(PYTHON) "$(PROJECT_DIR)/packaging/package.py" package --format "$(@:pack-%=%)" --jobs "$(JOBS)" --release "$(PACKAGE_RELEASE)"

# Keep the earlier spellings as aliases to the same commands.
package: pack
package-deb package-rpm package-arch: package-%: pack-%

install:
	$(PYTHON) "$(PROJECT_DIR)/packaging/package.py" install --format "$(PACK_FORMAT)" --jobs "$(JOBS)" --release "$(PACKAGE_RELEASE)"

isntall: install

# --- Local cleanup (settings and backups survive make clean) -----------------

clean:
	$(CMAKE) -E remove_directory "$(BUILD_DIR)"

reset-settings:
	@set -eu; \
	if [ -d "$(CONFIG_DIR)" ]; then \
		mkdir -p "$(LOCAL_DIR)/backups"; \
		backup_dir=$$(mktemp -d "$(LOCAL_DIR)/backups/settings-$$(date +%Y%m%d-%H%M%S)-XXXXXX"); \
		mv "$(CONFIG_DIR)" "$$backup_dir/config"; \
		printf 'Previous settings saved to %s/config\n' "$$backup_dir"; \
	fi; \
	mkdir -p "$(CONFIG_DIR)"; \
	printf 'Local settings reset: %s\n' "$(CONFIG_DIR)"

# --- Command reference -------------------------------------------------------

help:
	@help_title=''; help_command=''; help_muted=''; help_reset=''; \
	if [ -t 1 ] && [ "$${TERM:-dumb}" != dumb ] && [ -z "$${NO_COLOR+x}" ]; then \
		help_title=$$(printf '\033[1;35m'); \
		help_command=$$(printf '\033[1;36m'); \
		help_muted=$$(printf '\033[2m'); \
		help_reset=$$(printf '\033[0m'); \
	fi; \
	help_row() { printf '  %s  %b%-21s%b %s\n' "$$1" "$$help_command" "$$2" "$$help_reset" "$$3"; }; \
	printf '\n%b%s%b\n' "$$help_title" 'qpwgraph · local development' "$$help_reset"; \
	printf '%b%s%b\n\n' "$$help_muted" '────────────────────────────────────────────────────────────────────────' "$$help_reset"; \
	help_row '⚒︎' 'make [build]' 'Configure and build (default: release)'; \
	help_row '▶︎' 'make run' 'Build and launch with isolated settings'; \
	help_row '✓︎' 'make test' 'Build and run application/packaging tests'; \
	help_row '▣︎' 'make pack' 'Package for DIST=auto|deb|rpm|arch; shortcut: pack-<format>'; \
	help_row '↓︎' 'make install' 'Build and install via the native package manager'; \
	help_row '⚙︎' 'make configure' 'Refresh the CMake configuration'; \
	help_row '⌫︎' 'make clean' 'Remove only the selected DIST build'; \
	help_row '↺︎' 'make reset-settings' 'Back up and reset local settings (close the app first)'; \
	help_row 'ℹ︎' 'make help' 'Show this reference'; \
	printf '\n%b%s%b\n' "$$help_title" 'Options' "$$help_reset"; \
	printf '%s\n' '  Build/run: DIST=release|debug (default: release)' \
		'  Pack/install: DIST=auto|deb|rpm|arch (default: native system)' \
		'  JOBS=4  PW_REMOTE=pipewire-0' \
		'  CMAKE_ARGS="..."  ARGS="..."  PACKAGE_RELEASE=1'  '  NO_COLOR=1 disables terminal colours'; \
	printf '\n%b%s%b\n' "$$help_title" 'Examples' "$$help_reset"; \
	help_row '▶︎' 'make run DIST=debug' 'Launch the debug build'; \
	help_row '▣︎' 'make pack DIST=arch' 'Same as make pack-arch (on Arch family)'; \
	help_row '✓︎' 'make test JOBS=8' 'Build and test release using eight jobs'; \
	printf '\n%b%s%b\n' "$$help_title" 'Local files' "$$help_reset"; \
	printf '%s\n' \
		'  Builds:   local-test/build/<release|debug>/' \
		'  Settings: local-test/config/ (shared between both builds)' \
		'  Backups:  local-test/backups/' \
		'  Packages: local-test/packages/<deb|rpm|arch>/' ''
