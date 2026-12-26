# Simulateur PC (Ubuntu : libcurl4-openssl-dev libpng-dev libjpeg-dev libgif-dev libfreetype-dev)
CXX ?= g++
FLAGS = -std=gnu++17 -O1 -g -Wall -fsanitize=address,undefined $(shell pkg-config --cflags freetype2)
LIBS = -lcurl -lpng -ljpeg -lgif $(shell pkg-config --libs freetype2) -lpthread
CORE = $(wildcard ../source/core/*.cpp) $(wildcard ../source/ui/*.cpp)

QJS = ../third_party/quickjs
QOBJ = $(patsubst $(QJS)/%.c,obj/%.o,$(wildcard $(QJS)/*.c))

sim: sim.cpp $(CORE) $(QOBJ) $(wildcard ../source/*/*.hpp)
	$(CXX) $(FLAGS) -I$(QJS) -I../third_party/nanosvg sim.cpp $(CORE) $(QOBJ) -o $@ $(LIBS) -lm

obj/%.o: $(QJS)/%.c
	@mkdir -p obj
	$(CC) -O1 -w -D_GNU_SOURCE -c $< -o $@

clean:
	rm -rf sim simdata obj
.PHONY: clean
