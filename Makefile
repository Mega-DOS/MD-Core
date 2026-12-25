# Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
.PHONY: build run test

build:
	python3 -B tools/build.py

run: build
	python3 -Bu tools/q35.py $(Q35_ARGS)

test: build
	python3 -B tools/test_build.py
	python3 -B monitor/tests/test_serial_protocol.py
	python3 -Bu tools/q35.py --test $(Q35_ARGS)
