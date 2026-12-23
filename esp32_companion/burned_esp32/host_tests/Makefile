# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 T. Corven
# Additional permission under GNU GPL v3 section 7: see esp32_companion/LICENSE-EXCEPTION.md
# Host-side unit tests for the pure C++ parser. No ESP32 toolchain needed.
CXX      ?= g++
SRC_DIR  := ..
CXXFLAGS := -std=c++17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
            -fno-sanitize-recover=undefined -I$(SRC_DIR)

.PHONY: test cross clean

test: test_parse
	./test_parse

test_parse: test_parse.cpp $(SRC_DIR)/pr_esp_parse.cpp $(SRC_DIR)/pr_esp_parse.h
	$(CXX) $(CXXFLAGS) test_parse.cpp $(SRC_DIR)/pr_esp_parse.cpp -o $@

# Round-trip our formatter output through the Flipper core parser.
cross:
	./cross_check.sh

clean:
	rm -rf test_parse build_cross *.o
