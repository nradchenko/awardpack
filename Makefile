# SPDX-License-Identifier: GPL-2.0-or-later
CXX      ?= g++
CXXFLAGS ?= -std=c++11 -O2 -Wall
BINDIR   ?= build
BIN      := $(BINDIR)/awardpack
SRCS     := awardpack.cpp $(wildcard lzh/*.cpp) $(wildcard lzh/lzhEngine/*.cpp)

all: $(BIN)

$(BIN): $(SRCS) $(wildcard lzh/*.h) $(wildcard lzh/lzhEngine/*.h)
	@mkdir -p $(BINDIR)
	$(CXX) $(CXXFLAGS) -o $@ $(SRCS)

test: $(BIN)
	python3 -m unittest discover -s tests -v

clean:
	rm -f $(BIN)

.PHONY: all test clean
