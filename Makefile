# Meet mute fob: firmware, Chrome helper, mocks.
ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
FW := $(ROOT)/firmware
IDF_PORT_ARGS := $(if $(PORT),-p $(PORT),)

# Prefer an already-exported IDF, then common install locations.
IDF_EXPORT ?= $(if $(IDF_PATH),$(IDF_PATH)/export.sh,$(firstword $(wildcard \
	$(HOME)/esp/esp-idf/export.sh \
	$(HOME)/esp/v5.5.1/esp-idf/export.sh \
	$(HOME)/.espressif/esp-idf/export.sh \
	$(HOME)/.espressif/v5.5.1/esp-idf/export.sh \
	$(HOME)/Documents/Projects/esp-idf-v5.5.1/export.sh)))
# Optional: keep the same IDF Python that configured firmware/build.
# Login bash (`-l`) can reset PATH to a system Python that idf.py rejects.
IDF_PYTHON_ENV ?= $(firstword $(wildcard $(HOME)/.espressif/python_env/idf5.5_py*_env))

ifeq ($(IDF_PYTHON_ENV),)
IDF_RUN = bash -c '. "$(IDF_EXPORT)" >/dev/null;
else
IDF_RUN = bash -c 'export PATH="$(IDF_PYTHON_ENV)/bin:$$PATH"; . "$(IDF_EXPORT)" >/dev/null;
endif

.PHONY: help all set-target build flash monitor detect-port list-ports fullclean
.PHONY: extension extension-clean mocks linux-udev host-test clean release-pack
.PHONY: check-idf

help: ## Show available targets
	@grep -hE '^[a-zA-Z0-9_.-]+:.*?## .*$$' $(MAKEFILE_LIST) | sort | awk -F ':.*?## ' '{printf "  %-16s %s\n", $$1, $$2}'

check-idf:
	@if [ -z "$(IDF_EXPORT)" ] || [ ! -f "$(IDF_EXPORT)" ]; then \
		echo "ESP-IDF export.sh not found. Install ESP-IDF 5.5.1 and set IDF_PATH or IDF_EXPORT."; \
		exit 1; \
	fi

all: build extension ## Build firmware and pack the Chrome helper

set-target: check-idf ## Set ESP-IDF target chip to esp32s3
	cd $(FW) && $(IDF_RUN) idf.py set-target esp32s3'

build: check-idf ## Build 1.75C firmware
	cd $(FW) && $(IDF_RUN) idf.py build'

flash: check-idf ## Build and flash (PORT=/dev/cu.usbmodem…; auto-picks download port)
	@port="$(PORT)"; \
	if [ -z "$$port" ]; then \
		if [ -e /dev/cu.usbmodem101 ]; then port=/dev/cu.usbmodem101; \
		elif [ -e /dev/cu.usbmodem175C1 ]; then \
			echo "Meet Fob is running on /dev/cu.usbmodem175C1, which cannot flash."; \
			echo "Power the fob off, hold the bottom BOOT button, power it on, then rerun make flash."; \
			exit 1; \
		fi; \
	fi; \
	if [ "$$port" = "/dev/cu.usbmodem175C1" ]; then \
		echo "PORT=/dev/cu.usbmodem175C1 is the running Meet Fob app, not the bootloader."; \
		echo "Power the fob off, hold the bottom BOOT button, power it on, then: make flash PORT=/dev/cu.usbmodem101"; \
		exit 1; \
	fi; \
	cd $(FW) && $(IDF_RUN) idf.py $(if $(PORT),-p $(PORT),$$port) flash'

monitor: check-idf ## Open serial monitor (PORT=/dev/…)
	cd $(FW) && $(IDF_RUN) idf.py $(IDF_PORT_ARGS) monitor'

detect-port: ## Detect USB serial port
	@bash "$(ROOT)/scripts/detect-port.sh"

list-ports: ## List USB serial ports
	@bash "$(ROOT)/scripts/detect-port.sh" --list

fullclean: ## Remove firmware build dir
	@if [ -f "$(FW)/build/CMakeCache.txt" ]; then \
		$(MAKE) check-idf; \
		cd $(FW) && $(IDF_RUN) idf.py fullclean'; \
	else \
		rm -rf "$(FW)/build"; \
	fi

extension: ## Pack the Chrome helper zip
	mkdir -p $(ROOT)/extension/dist
	cd $(ROOT)/extension && zip -qr dist/meet-fob-helper.zip manifest.json session.html session.css src icons vendor
	@echo "Packed extension/dist/meet-fob-helper.zip"

extension-clean: ## Remove packed helper zip
	rm -rf $(ROOT)/extension/dist

release-pack: build extension ## Pack firmware and helper artifacts for a GitHub release
	bash "$(ROOT)/scripts/package-release.sh"

mocks: ## Serve round-screen mocks on localhost:8765
	cd $(ROOT)/mocks && python3 -m http.server 8765

linux-udev: ## Print the Linux udev rule for USB Call control
	@cat $(ROOT)/linux/99-meet-fob.rules
	@echo "Install with: sudo cp linux/99-meet-fob.rules /etc/udev/rules.d/ && sudo udevadm control --reload"

host-test: ## Run protocol and arbiter tests on the host
	cc -std=c11 -Wall -Werror -I $(FW)/main -I $(ROOT)/protocol \
		$(FW)/main/meet_arbiter.c $(FW)/host_test/test_meet_fob.c \
		-o $(FW)/host_test/test_meet_fob
	$(FW)/host_test/test_meet_fob

clean: fullclean extension-clean ## Firmware clean plus helper pack cleanup
	rm -f $(FW)/host_test/test_meet_fob
