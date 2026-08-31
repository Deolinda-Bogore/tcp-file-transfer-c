CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c11 -pedantic
LDFLAGS =
SERVER_LDLIBS = -pthread
COMMON_OBJECTS = protocol.o

all: server client

server: server.o $(COMMON_OBJECTS)
	$(CC) $(CFLAGS) server.o $(COMMON_OBJECTS) -o server $(SERVER_LDLIBS)

client: client.o $(COMMON_OBJECTS)
	$(CC) $(CFLAGS) client.o $(COMMON_OBJECTS) -o client

server.o: server.c protocol.h
	$(CC) $(CFLAGS) -c server.c

client.o: client.c protocol.h
	$(CC) $(CFLAGS) -c client.c

protocol.o: protocol.c protocol.h
	$(CC) $(CFLAGS) -c protocol.c

clean:
	rm -f server client *.o

.PHONY: all clean

