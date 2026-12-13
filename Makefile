CC       = gcc
CPPFLAGS = -D_GNU_SOURCE
CFLAGS   = -Wall -Wextra -Wpedantic -Wconversion -std=c11 -O2 -g
LDLIBS   = -lm
TARGET   = circle_mc
SOURCES  = src/main.c src/options.c src/monte_carlo.c src/parallel.c

all: $(TARGET)

$(TARGET): $(SOURCES) src/lab.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $(TARGET) $(SOURCES) $(LDLIBS)

clean:
	rm -f $(TARGET) *.o

.PHONY: all clean
