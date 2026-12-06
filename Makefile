CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall

all: build/test_shanten build/test_score build/test_ev build/sanma_bot

build/test_shanten: engine/shanten.cpp engine/shanten.h tests/test_shanten.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine engine/shanten.cpp tests/test_shanten.cpp -o $@

build/test_score: engine/shanten.cpp engine/score.cpp engine/shanten.h engine/score.h tests/test_score.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine engine/shanten.cpp engine/score.cpp tests/test_score.cpp -o $@

build/test_ev: engine/shanten.cpp engine/score.cpp engine/ev.cpp engine/shanten.h engine/score.h engine/ev.h tests/test_ev.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine engine/shanten.cpp engine/score.cpp engine/ev.cpp tests/test_ev.cpp -o $@

build/sanma_bot: engine/shanten.cpp engine/shanten.h bot/main.cpp third_party/nlohmann/json.hpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine -Ithird_party engine/shanten.cpp bot/main.cpp -o $@

build/bench_bestdiscard: engine/shanten.cpp engine/shanten.h bench/bench_bestdiscard.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Iengine engine/shanten.cpp bench/bench_bestdiscard.cpp -o $@

test: build/test_shanten build/test_score build/test_ev
	./build/test_shanten
	./build/test_score
	./build/test_ev

smoke: build/sanma_bot
	./scripts/smoke_test.sh

bench: build/bench_bestdiscard
	./build/bench_bestdiscard

clean:
	rm -rf build

.PHONY: all test smoke bench clean
