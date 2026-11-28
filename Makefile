CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -Wpedantic -O2 -g
LIB     := bb_crc32c.c bb_recover.c bb_writer.c bb_parse.c

ifeq ($(OS),Windows_NT)
SANITIZER_FLAGS ?=
else
SANITIZER_FLAGS ?= -fsanitize=address,undefined -fno-sanitize-recover=all
endif

all: test bbdump emit_demo

test: test_bb.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) $(SANITIZER_FLAGS) -o test_bb test_bb.c $(LIB) -lm
	./test_bb

bbdump: bbdump.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) -o bbdump bbdump.c $(LIB) -lm

emit_demo: emit_demo.c test_bb.c $(LIB) bb_format.h
	$(CC) $(CFLAGS) -o emit_demo emit_demo.c $(LIB) -lm

clean:
	rm -f test_bb bbdump emit_demo
