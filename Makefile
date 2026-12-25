# Makefile  |  Build and exercise the disposable Stage 0 machine.
#
# All recipes run on the host. Python selects the cross-compiler and starts
# QEMU for run, display and test. See tools/docs/README.md.
#
# Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

CLANG ?= clang

.PHONY: build run display test test-display

build:
	python3 -B tools/build.py

run: build
	python3 -Bu tools/q35.py $(Q35_ARGS)

display: build
	python3 -Bu tools/q35.py --display $(Q35_ARGS)

test-display:
	mkdir -p .build
	$(CLANG) -std=c23 -Wall -Wextra -Werror -DMD_STACK_BYTES=16384 \
		display/tests/test_display.c display/text.c hal/video.c monitor/monitor.c monitor/stream.c \
		-o .build/test-display
	.build/test-display

test: build test-display
	python3 -B tools/test_docs.py
	python3 -B tools/test_build.py
	python3 -B monitor/tests/test_serial_protocol.py
	python3 -Bu tools/q35.py --test $(Q35_ARGS)
