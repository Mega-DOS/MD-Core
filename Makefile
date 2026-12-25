# Makefile  |  Build and exercise the disposable Stage 0 machine.
#
# All recipes run on the host. Python selects the cross-compiler and starts
# QEMU only for run and test. See tools/docs/README.md.
#
# Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

.PHONY: build run test

build:
	python3 -B tools/build.py

run: build
	python3 -Bu tools/q35.py $(Q35_ARGS)

test: build
	python3 -B tools/test_docs.py
	python3 -B tools/test_build.py
	python3 -B monitor/tests/test_serial_protocol.py
	python3 -Bu tools/q35.py --test $(Q35_ARGS)
