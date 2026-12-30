# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 T. Corven
CC ?= gcc
CORE := ../core
CFLAGS := -std=c99 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$(CORE)
CORE_SRCS := $(wildcard $(CORE)/*.c)
HDRS := $(wildcard $(CORE)/*.h) sigfile.h
DEFAULTS := ../files/signatures_default.txt

all: test_core test_marauder test_caps test_hitlog

test_core: $(CORE_SRCS) test_core.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) test_core.c

test_marauder: $(CORE_SRCS) test_marauder.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) test_marauder.c

test: test_core test_marauder test_caps test_hitlog
	./test_core
	./test_marauder
	./test_caps
	./test_hitlog

test_caps: $(CORE_SRCS) test_caps.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) test_caps.c

test_hitlog: $(CORE_SRCS) test_hitlog.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) test_hitlog.c

clean:
	rm -f test_core test_marauder test_caps test_hitlog

.PHONY: all test clean
