# Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause
SHELL := /bin/bash
.SHELLFLAGS := -eu -o pipefail -c
.DEFAULT_GOAL := test
GEM5 ?= $(abspath ../../../build/RISCV/gem5.opt)
.PHONY: build test test-lifecycle clean
build:
	+$(MAKE) -f guest.mk guest

test: build
	python3 run_tests.py --suite behavior --gem5 "$(GEM5)"

test-lifecycle: build
	python3 run_tests.py --suite lifecycle --gem5 "$(GEM5)"

clean:
	+$(MAKE) -f guest.mk clean
