# Makefile  |  Build and exercise the disposable Stage 0 machine.
#
# All recipes run on the host. Python selects the cross-compiler and starts
# QEMU for run, display, keyboard, recovery, artifacts and test. See tools/docs/README.md.
#
# Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

CLANG ?= clang
ARCH ?= x86_64
PLATFORM ?= q35
export ARCH PLATFORM

.PHONY: build arm portable programs run display keyboard recovery artifacts dma native billy test regression test-host test-display test-keys test-buffers test-transfer test-process test-target test-memory test-virt test-discovery test-apic test-cpu test-console test-route test-windows test-remapping

build:
	python3 -B tools/build.py

portable:
	python3 -B tools/test_portable.py
	python3 -B tools/portable.py

programs:
	python3 -B tools/build_programs.py

arm:
	ARCH=aarch64 PLATFORM=virt python3 -B tools/build.py --negative
	ARCH=aarch64 PLATFORM=virt python3 -Bu tools/virt.py --negative $(VIRT_ARGS)

run: build
ifeq ($(ARCH)/$(PLATFORM),aarch64/virt)
	python3 -Bu tools/virt.py $(VIRT_ARGS)
else
	python3 -Bu tools/q35.py $(Q35_ARGS)
endif

display: build
	python3 -Bu tools/q35.py --display $(Q35_ARGS)

keyboard: build
	python3 -Bu tools/q35.py --keyboard $(Q35_ARGS)

recovery: build
	python3 -Bu tools/q35.py --recovery $(Q35_ARGS)

artifacts: build
	python3 -Bu tools/q35.py --artifacts $(Q35_ARGS)

billy: build
	python3 -Bu tools/q35.py --billy $(Q35_ARGS)

native: build programs
	python3 -Bu tools/q35.py --native $(Q35_ARGS)

dma: build
	python3 -Bu tools/q35.py --dma $(Q35_ARGS)

test-display:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/x86_64/presentation.c hal/q35/evidence.c display/tests/test_display.c display/text.c hal/video.c \
		boot/map.c boot/route.c monitor/monitor.c monitor/hex.c monitor/disk.c driver/gpt.c monitor/program.c monitor/buffers.c monitor/stream.c monitor/transfer.c -o .build/test-display
	.build/test-display

test-target:
	python3 -B tools/program.py .build/fixtures
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		monitor/tests/test_target.c display/text.c boot/map.c boot/route.c monitor/monitor.c monitor/hex.c monitor/disk.c driver/gpt.c \
		monitor/program.c monitor/buffers.c monitor/stream.c monitor/transfer.c -o .build/test-target
	.build/test-target .build/fixtures/EXIT.EXE
	for enabled in 0 1; do \
		$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 -DENABLE_ENTRY=$$enabled \
		monitor/tests/test_program.c monitor/program.c monitor/buffers.c -o .build/test-program && \
		.build/test-program .build/fixtures/EXIT.EXE || exit 1; \
	done

test-virt:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_virt.c hal/virt/binding.c boot/map.c -o .build/test-virt
	.build/test-virt
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_tree.c hal/virt/tree.c -o .build/test-tree
	.build/test-tree

test-memory:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		microkernel/tests/test_memory.c microkernel/memory.c boot/map.c -o .build/test-memory
	.build/test-memory

test-windows:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_bar.c hal/q35/bar.c -o .build/test-bar
	.build/test-bar
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_msix.c hal/q35/msix.c -o .build/test-msix
	.build/test-msix
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_window.c hal/x86_64/window.c -o .build/test-window
	.build/test-window

test-remapping:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_dmar.c hal/q35/dmar.c hal/q35/bar.c -o .build/test-dmar
	.build/test-dmar
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_vtd.c hal/q35/vtd_layout.c -o .build/test-vtd
	.build/test-vtd

test-route:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror hal/tests/test_identity.c -o .build/test-identity
	.build/test-identity
	$(CLANG) -std=c23 -Wall -Wextra -Werror hal/tests/test_namespace.c -o .build/test-namespace
	.build/test-namespace
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		boot/tests/test_route.c boot/route.c monitor/disk.c driver/gpt.c -o .build/test-route
	.build/test-route

test-console:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror hal/tests/test_resources.c hal/q35/resources.c -o .build/test-resources
	.build/test-resources
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 hal/tests/test_uart_io.c -o .build/test-uart-io
	.build/test-uart-io

test-cpu:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror hal/tests/test_capabilities.c -o .build/test-capabilities
	.build/test-capabilities

test-apic:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_apic.c hal/q35/bar.c -o .build/test-apic
	.build/test-apic
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_madt.c hal/q35/madt.c hal/q35/bar.c -o .build/test-madt
	.build/test-madt

test-discovery:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		hal/tests/test_discovery.c hal/q35/discovery.c microkernel/memory.c boot/map.c -o .build/test-discovery
	.build/test-discovery

test-keys:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror hal/tests/test_keys.c hal/keys.c -o .build/test-keys
	.build/test-keys

test-buffers:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		monitor/tests/test_buffers.c monitor/hex.c monitor/buffers.c -o .build/test-buffers
	.build/test-buffers

test-process:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		microkernel/tests/test_process.c microkernel/process.c monitor/buffers.c -o .build/test-process
	.build/test-process

test-transfer:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		monitor/tests/test_transfer.c monitor/transfer.c monitor/buffers.c -o .build/test-transfer
	.build/test-transfer
	python3 -B tools/test_artifacts.py

test-host: portable test-display test-keys test-buffers test-transfer test-process test-target test-memory test-virt test-discovery test-apic test-cpu test-console test-route test-windows test-remapping
ifeq ($(shell uname -s),Darwin)
	$(CLANG) -fobjc-arc -Wall -Wextra -Werror -fsyntax-only tools/mac_view.m
endif
	python3 -B tools/test_docs.py
	python3 -B tools/test_switch.py
	python3 -B tools/test_build.py
	python3 -B tools/test_ports.py
	python3 -B tools/test_arm_stack.py
	python3 -B tools/test_virt.py
	python3 -B tools/test_engine.py
	python3 -B tools/test_regression.py
	python3 -B monitor/tests/test_serial_protocol.py

regression:
	python3 -Bu tools/regression.py $(REGRESSION_ARGS)

test: test-host build programs
	python3 -Bu tools/q35.py --test $(Q35_ARGS)
