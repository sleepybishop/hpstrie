# Makefile for Poptrie library and tests

CC = gcc
CFLAGS = -O3 -march=native -Wall -Wextra -g -I.
LDFLAGS =

CXX = g++
CXXFLAGS = -O3 -march=native -Wall -Wextra -g -I.

# Targets
PIXOS_OBJS = deps/poptrie_pixos/poptrie_pixos_core.o deps/poptrie_pixos/poptrie_pixos_4.o deps/poptrie_pixos/poptrie_pixos_6.o deps/poptrie_pixos/poptrie_pixos_buddy.o t/util/bench_pixos.o

deps/poptrie_pixos/poptrie_pixos_core.o: deps/poptrie_pixos/poptrie.c
	$(CC) $(CFLAGS) -Ideps/poptrie_pixos -Dpoptrie6_lookup=pixos_poptrie6_lookup -c deps/poptrie_pixos/poptrie.c -o $@

deps/poptrie_pixos/poptrie_pixos_4.o: deps/poptrie_pixos/poptrie4.c
	$(CC) $(CFLAGS) -Ideps/poptrie_pixos -Dpoptrie6_lookup=pixos_poptrie6_lookup -c deps/poptrie_pixos/poptrie4.c -o $@

deps/poptrie_pixos/poptrie_pixos_6.o: deps/poptrie_pixos/poptrie6.c
	$(CC) $(CFLAGS) -Ideps/poptrie_pixos -Dpoptrie6_lookup=pixos_poptrie6_lookup -c deps/poptrie_pixos/poptrie6.c -o $@

deps/poptrie_pixos/poptrie_pixos_buddy.o: deps/poptrie_pixos/buddy.c
	$(CC) $(CFLAGS) -Ideps/poptrie_pixos -Dpoptrie6_lookup=pixos_poptrie6_lookup -c deps/poptrie_pixos/buddy.c -o $@

t/util/bench_pixos.o: t/util/bench_pixos.c
	$(CC) $(CFLAGS) -Ideps/poptrie_pixos -Dpoptrie6_lookup=pixos_poptrie6_lookup -c t/util/bench_pixos.c -o $@

all: test_poptrie test_cpp

poptrie.o: poptrie.c poptrie.h
	$(CC) $(CFLAGS) -c poptrie.c -o poptrie.o

sparse_louds.o: sparse_louds.c sparse_louds.h
	$(CC) $(CFLAGS) -c sparse_louds.c -o sparse_louds.o

hpstrie.o: hpstrie.c hpstrie.h poptrie.h sparse_louds.h
	$(CC) $(CFLAGS) -c hpstrie.c -o hpstrie.o

test_poptrie: t/util/test_poptrie.o poptrie.o sparse_louds.o hpstrie.o $(PIXOS_OBJS)
	$(CC) $(CFLAGS) t/util/test_poptrie.o poptrie.o sparse_louds.o hpstrie.o $(PIXOS_OBJS) -o test_poptrie $(LDFLAGS)

t/util/test_poptrie.o: t/util/test_poptrie.c poptrie.h hpstrie.h sparse_louds.h
	$(CC) $(CFLAGS) -c t/util/test_poptrie.c -o t/util/test_poptrie.o

test_cpp: t/util/test_cpp.o poptrie.o sparse_louds.o hpstrie.o $(PIXOS_OBJS)
	$(CXX) $(CXXFLAGS) t/util/test_cpp.o poptrie.o sparse_louds.o hpstrie.o $(PIXOS_OBJS) -o test_cpp $(LDFLAGS)

t/util/test_cpp.o: t/util/test_cpp.cpp poptrie.h hpstrie.h sparse_louds.h arena.h
	$(CXX) $(CXXFLAGS) -c t/util/test_cpp.cpp -o t/util/test_cpp.o

run: test_poptrie test_cpp
	./test_poptrie
	./test_cpp

check: test_poptrie test_cpp
	prove -v t/

test: check

clean:
	rm -f *.o t/util/*.o deps/poptrie_pixos/*.o test_poptrie test_cpp

# Code formatting target
indent:
	@if which clang-format >/dev/null 2>&1; then \
		echo "Formatting code with clang-format..."; \
		clang-format -i *.c *.h; \
		clang-format -i t/util/*.c t/util/*.cpp; \
	elif which indent >/dev/null 2>&1; then \
		echo "Formatting code with indent..."; \
		indent *.c *.h; \
		indent t/util/*.c; \
	else \
		echo "No formatter (clang-format or indent) found. Code not formatted."; \
	fi

.PHONY: all clean run indent check test
