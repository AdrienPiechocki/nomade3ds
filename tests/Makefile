CXX ?= g++
SRC = $(addprefix ../source/core/,text.cpp url.cpp html.cpp css.cpp document.cpp layout.cpp)

test: test_core
	./test_core

test_core: test_core.cpp $(SRC) $(wildcard ../source/core/*.hpp)
	$(CXX) -std=gnu++17 -g -O1 -Wall -fsanitize=address,undefined -fno-sanitize-recover=all test_core.cpp $(SRC) -o $@

clean:
	rm -f test_core
.PHONY: test clean
