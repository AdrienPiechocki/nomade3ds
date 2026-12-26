CXX ?= g++
CC ?= gcc
SRC = $(addprefix ../source/core/,text.cpp url.cpp html.cpp css.cpp document.cpp layout.cpp script.cpp svg.cpp log.cpp)
QJS = ../third_party/quickjs
QOBJ = $(patsubst $(QJS)/%.c,obj/%.o,$(wildcard $(QJS)/*.c))

test: test_core
	./test_core

obj/%.o: $(QJS)/%.c
	@mkdir -p obj
	$(CC) -O1 -g -w -D_GNU_SOURCE -c $< -o $@

test_core: test_core.cpp $(SRC) $(QOBJ) $(wildcard ../source/core/*.hpp)
	$(CXX) -std=gnu++17 -g -O1 -Wall -fsanitize=address,undefined -fno-sanitize-recover=all -I$(QJS) -I../third_party/nanosvg test_core.cpp $(SRC) $(QOBJ) -o $@ -lm -lpthread

clean:
	rm -rf test_core obj
.PHONY: test clean
