CC      = gcc
CFLAGS  = -Wall -Wextra -g -pthread
TARGET  = chat_server
SRCS    = server.c logger.c
OBJS    = $(SRCS:.c=.o)

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^
	@echo "Derleme başarılı: ./$(TARGET)"

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

run: all
	./$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET) server.log
	@echo "Temizlendi."
