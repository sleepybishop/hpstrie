# Makefile for Poptrie library and tests

CC = gcc
CFLAGS = -O3 -march=native -Wall -Wextra -g -I. -DPOPTRIE_SUCCINCT_64 -DPOPTRIE_SUCCINCT_COMPACT
LDFLAGS =

CXX = g++
CXXFLAGS = -O3 -march=native -Wall -Wextra -g -I. -DPOPTRIE_SUCCINCT_64 -DPOPTRIE_SUCCINCT_COMPACT

# Targets

all: test_poptrie test_range_array test_cpp

poptrie.o: poptrie.c poptrie.h
	$(CC) $(CFLAGS) -c poptrie.c -o poptrie.o

sparse_louds.o: sparse_louds.c sparse_louds.h
	$(CC) $(CFLAGS) -c sparse_louds.c -o sparse_louds.o

hpstrie.o: hpstrie.c hpstrie.h poptrie.h sparse_louds.h
	$(CC) $(CFLAGS) -c hpstrie.c -o hpstrie.o

range_array.o: range_array.c range_array.h poptrie.h arena.h
	$(CC) $(CFLAGS) -c range_array.c -o range_array.o

test_poptrie: t/util/test_poptrie.o poptrie.o sparse_louds.o hpstrie.o
	$(CC) $(CFLAGS) t/util/test_poptrie.o poptrie.o sparse_louds.o hpstrie.o -o test_poptrie $(LDFLAGS)

t/util/test_poptrie.o: t/util/test_poptrie.c poptrie.h hpstrie.h sparse_louds.h
	$(CC) $(CFLAGS) -c t/util/test_poptrie.c -o t/util/test_poptrie.o

test_range_array: t/util/test_range_array.o range_array.o poptrie.o
	$(CC) $(CFLAGS) t/util/test_range_array.o range_array.o poptrie.o -o test_range_array $(LDFLAGS)

t/util/test_range_array.o: t/util/test_range_array.c range_array.h poptrie.h arena.h
	$(CC) $(CFLAGS) -c t/util/test_range_array.c -o t/util/test_range_array.o

test_cpp: t/util/test_cpp.o poptrie.o sparse_louds.o hpstrie.o
	$(CXX) $(CXXFLAGS) t/util/test_cpp.o poptrie.o sparse_louds.o hpstrie.o -o test_cpp $(LDFLAGS)

t/util/test_cpp.o: t/util/test_cpp.cpp poptrie.h hpstrie.h sparse_louds.h arena.h
	$(CXX) $(CXXFLAGS) -c t/util/test_cpp.cpp -o t/util/test_cpp.o

run: test_poptrie test_range_array test_cpp
	./test_poptrie
	./test_range_array
	./test_cpp

check: test_poptrie test_range_array test_cpp
	prove -v t/

test: check

clean:
	rm -f *.o t/util/*.o test_poptrie test_range_array test_cpp

# Code formatting target
indent:
	clang-format -i *.c *.h t/util/*.c t/util/*.cpp

format-check:
	@command -v clang-format >/dev/null || { echo "clang-format is required"; exit 1; }
	clang-format --dry-run --Werror *.c *.h t/util/*.c t/util/*.cpp

.PHONY: all clean run indent format-check check test
