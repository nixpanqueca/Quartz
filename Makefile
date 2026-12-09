# Cubic System Software - Makefile for WSL/Linux
# Uses i686-linux-gnu cross-compiler.

CC = i686-linux-gnu-gcc
AS = nasm
LD = i686-linux-gnu-ld
MKRESCUE = grub-mkrescue

CFLAGS = -ffreestanding -O2 -Wall -Wextra -nostdlib -nostdinc \
         -isystem $(shell $(CC) -print-file-name=include) \
         -Isrc/kernel \
         -fno-builtin -fno-stack-protector -nostartfiles -nodefaultlibs -m32 \
         -fno-pic -fno-pie -mpreferred-stack-boundary=2
ASFLAGS = -f elf32
LDFLAGS = -T linker.ld -nostdlib
LIBGCC = $(shell $(CC) -print-libgcc-file-name)

BUILD_DIR = build
KERNEL = $(BUILD_DIR)/quartz.elf
ISO = $(BUILD_DIR)/quartz.iso

# Resolucao pedida ao GRUB (o mais proximo disponivel na maquina e usado).
# Rode `videoinfo` no console do GRUB (tecla c no menu) para ver os modos
# suportados pela sua VM e passe outro valor: make iso GFX_MODE=1280x800x32
GFX_MODE ?= 1280x720x32

.PHONY: all clean iso run check-tools FORCE
.NOTPARALLEL:

all: check-tools $(KERNEL)
	@echo "Build complete! :D"

iso: check-tools $(ISO)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Boot assembly
$(BUILD_DIR)/boot.o: src/boot/boot.asm | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

$(BUILD_DIR)/isr.o: src/boot/isr.asm | $(BUILD_DIR)
	$(AS) $(ASFLAGS) $< -o $@

# Kernel C sources
$(BUILD_DIR)/%.o: src/kernel/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

KERNEL_OBJS = $(BUILD_DIR)/boot.o $(BUILD_DIR)/isr.o \
              $(BUILD_DIR)/quartz.o $(BUILD_DIR)/console.o \
              $(BUILD_DIR)/interrupt.o $(BUILD_DIR)/timer.o $(BUILD_DIR)/ttf.o \
              $(BUILD_DIR)/rtc.o $(BUILD_DIR)/mem.o \
              $(BUILD_DIR)/keyboard.o $(BUILD_DIR)/mouse.o $(BUILD_DIR)/fs.o \
              $(BUILD_DIR)/disk.o \
              $(BUILD_DIR)/framebuffer.o \
              $(BUILD_DIR)/png.o \
              $(BUILD_DIR)/fb_font.o \
              $(BUILD_DIR)/openspark.o \
              $(BUILD_DIR)/prism.o \
              $(BUILD_DIR)/shell.o

$(KERNEL): $(KERNEL_OBJS) linker.ld
	$(LD) $(LDFLAGS) $(KERNEL_OBJS) $(LIBGCC) -o $@

$(BUILD_DIR)/grub.cfg: FORCE | $(BUILD_DIR)
	@echo 'set timeout=1' > $@
	@echo 'set default=0' >> $@
	@echo '' >> $@
	@echo 'menuentry "Cubic System Software" {' >> $@
	@echo '    set gfxpayload=$(GFX_MODE)' >> $@
	@echo '    multiboot /boot/quartz.elf' >> $@
	@cd disk && find . -type f | sort | while read f; do \
		name="$${f#./}"; \
		echo "    module /$$name $$name" >> ../$@; \
	done
	@echo '    boot' >> $@
	@echo '}' >> $@

FORCE:

$(ISO): $(KERNEL) $(BUILD_DIR)/grub.cfg
	mkdir -p $(BUILD_DIR)/iso/boot/grub
	cp $(KERNEL) $(BUILD_DIR)/iso/boot/quartz.elf
	cp $(BUILD_DIR)/grub.cfg $(BUILD_DIR)/iso/boot/grub/grub.cfg
	-cp -r disk/* $(BUILD_DIR)/iso/ 2>/dev/null
	$(MKRESCUE) -o $@ $(BUILD_DIR)/iso

run: $(ISO)
	@echo "ISO pronta: $(ISO)"
	@echo "Leve este arquivo para o VMware (ou qualquer hipervisor) e boot ele."

clean:
	rm -rf $(BUILD_DIR)

check-tools:
	@missing=0; \
	for tool in $(CC) $(LD) $(AS); do \
		if ! command -v $$tool >/dev/null 2>&1; then \
			echo "ERROR: $$tool is not installed."; \
			missing=1; \
		fi; \
	done; \
	if [ $$missing -ne 0 ]; then \
		echo ""; \
		echo "Quartz needs the i686 cross toolchain:"; \
		echo "  sudo apt install gcc-i686-linux-gnu binutils-i686-linux-gnu nasm grub-pc-bin xorriso mtools"; \
		exit 1; \
	fi
