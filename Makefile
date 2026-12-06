CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall

all: build/test_shanten build/sanma_bot

build/test_shanten: engine/shanten.cpp engine/shanten.h tests/test_shanten.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine engine/shanten.cpp tests/test_shanten.cpp -o $@

build/sanma_bot: engine/shanten.cpp engine/shanten.h bot/main.cpp third_party/nlohmann/json.hpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine -Ithird_party engine/shanten.cpp bot/main.cpp -o $@

test: build/test_shanten
	./build/test_shanten

smoke: build/sanma_bot
	./scripts/smoke_test.sh

clean:
	rm -rf build

.PHONY: all test smoke clean
