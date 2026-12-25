# Simulateur PC (Ubuntu : libcurl4-openssl-dev libpng-dev libjpeg-dev libgif-dev libfreetype-dev)
CXX ?= g++
FLAGS = -std=gnu++17 -O1 -g -Wall -fsanitize=address,undefined $(shell pkg-config --cflags freetype2)
LIBS = -lcurl -lpng -ljpeg -lgif $(shell pkg-config --libs freetype2) -lpthread
CORE = $(wildcard ../source/core/*.cpp) $(wildcard ../source/ui/*.cpp)

sim: sim.cpp $(CORE) $(wildcard ../source/*/*.hpp)
	$(CXX) $(FLAGS) sim.cpp $(CORE) -o $@ $(LIBS)

clean:
	rm -rf sim simdata
.PHONY: clean
