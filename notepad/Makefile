CC:=gcc
CFLAGS:=-Os -mwindows -fno-ident -ffunction-sections -fdata-sections
LDFLAGS:=-s -Wl,--gc-sections
LDLIBS:=-lcomdlg32 -lgdi32 -lcomctl32 -lshell32
all:
	$(CC) $(CFLAGS) notepad_2.c -o notepad.exe $(LDFLAGS) $(LDLIBS)
clean:
	rm -f notepad.exe
