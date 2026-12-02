CC?=cc
CFLAGS?=-O2 -Wall -Wextra -Wpedantic
CPPFLAGS?=
LDLIBS+=-lucl -larchive -lmd

all: fba

fba: src/fba.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ src/fba.c $(LDLIBS)

clean:
	rm -f fba

.PHONY: all clean
