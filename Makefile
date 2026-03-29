SMP_NUM := 1

CC = riscv64-unknown-elf-gcc
CFLAGS = -nostdlib -nostartfiles -static -march=rv64imac -mabi=lp64 -mcmodel=medany -Wall -Wextra -Wno-main -g
LDFLAGS = -T linker.ld
OBJDUMP = riscv64-unknown-elf-objdump

TARGET = multihart.elf
SOURCES = crt.S main.c
OBJECTS = $(SOURCES:.S=.o)
OBJECTS := $(OBJECTS:.c=.o)

CFLAGS += -DSMP_NUM=$(SMP_NUM)

qemu_trace := qemu_$(TARGET).log

QEMU_FLAGS := \
	-machine virt \
	-smp $(SMP_NUM) \
	-nographic \
	-bios none \
	-d cpu \
	-D $(qemu_trace) \
	-kernel $(TARGET)

all: $(TARGET) disasm

$(TARGET): $(OBJECTS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.S
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJECTS) $(TARGET) $(qemu_trace) $(TARGET).dump

run: $(TARGET)
	qemu-system-riscv64 $(QEMU_FLAGS)

debug: $(TARGET)
	qemu-system-riscv64 $(QEMU_FLAGS) -s -S &
	gdb-multiarch -ex "target remote localhost:1234" $(TARGET)

disasm: $(TARGET)
	$(OBJDUMP) -d $(TARGET) >$(TARGET).dump

.PHONY: all clean run debug disasm
