CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -Wpedantic -O2 -g
LIB     := bb_crc32c.c bb_recover.c bb_writer.c bb_parse.c

.PHONY: all test test-asan bbdump emit_demo demo clean

all: test bbdump emit_demo

test: test_bb.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) -o test_bb test_bb.c $(LIB) -lm
	./test_bb

test-asan: test_bb.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -fno-sanitize-recover=all -o test_bb_asan test_bb.c $(LIB) -lm
	./test_bb_asan

bbdump: bbdump.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) -o bbdump bbdump.c $(LIB) -lm

emit_demo: emit_demo.c test_bb.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) -o emit_demo emit_demo.c $(LIB) -lm

demo: emit_demo bbdump
	./emit_demo demo.bin
	./bbdump demo.bin

clean:
	rm -f test_bb test_bb_asan bbdump emit_demo
