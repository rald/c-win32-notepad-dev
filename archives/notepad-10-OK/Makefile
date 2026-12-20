CC      := gcc
TARGET  := notepad.exe
SRC     := notepad.c
OBJ     := $(SRC:.c=.o)

CFLAGS  := -Os -Wall -Wextra -mwindows
LDFLAGS := -s -mwindows
LDLIBS  := -lcomdlg32 -lgdi32 -lcomctl32 -lshell32

.PHONY: all run clean rebuild

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(LDFLAGS) $^ -o $@ $(LDLIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(OBJ) $(TARGET)

rebuild: clean all
