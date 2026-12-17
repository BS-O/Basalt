# Basalt M0 build (Limine Boot Protocol, ADR-002/005)
#
# Host: WSL2 Debian (wsl.exe -d Debian --). Tools: gcc/g++, make, xorriso,
# qemu-system-x86, python3. See README.md.

BUILD   := build
KERNEL  := $(BUILD)/basalt.elf
ISO     := $(BUILD)/basalt.iso
ISOROOT := $(BUILD)/iso_root

CC  := gcc
CXX := g++
LD  := ld

QEMU   := qemu-system-x86_64
LIMINE := third_party/limine/limine
FONT   := third_party/terminus/terminus_font.h

WARN     := -Wall -Wextra -Wno-unused-parameter
# Pin the ISA baseline: newer distro compilers can default to x86-64-v2/v3 and
# emit BMI2 (e.g. shrx), which QEMU's default CPU does not implement.
MARCH    := -march=x86-64 -mtune=generic
KCFLAGS  := -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector \
            -fno-asynchronous-unwind-tables -fno-plt \
            -mno-red-zone -mno-mmx -mno-sse -mno-80387 -mgeneral-regs-only \
            -mcmodel=kernel $(MARCH) -Ithird_party/limine -Ithird_party/terminus \
            -Iarch/x86 -Ikernel -Ilib/kstd -Ithird_party/basalt_font \
            $(WARN) -O2 -g -MMD -MP
CFLAGS   := $(KCFLAGS) -std=gnu11
CXXFLAGS := $(KCFLAGS) -std=gnu++17 -fno-exceptions -fno-rtti -fno-use-cxa-atexit
ASFLAGS  := $(KCFLAGS)

# --- M5.2 installer variant -------------------------------------------
# `make INSTALLER=1` builds the same kernel with the installer as its main
# entry point instead of the shell, and produces build/basalt-install.iso.
# Objects land in a separate directory so the two variants never mix.
ifeq ($(INSTALLER),1)
  BUILD   := build/installer
  KERNEL  := $(BUILD)/basalt-install.elf
  ISO     := $(BUILD)/basalt-install.iso
  ISOROOT := $(BUILD)/iso_root
  KCFLAGS += -DBASALT_INSTALLER=1
  CFLAGS   := $(KCFLAGS) -std=gnu11
  CXXFLAGS := $(KCFLAGS) -std=gnu++17 -fno-exceptions -fno-rtti -fno-use-cxa-atexit
  ASFLAGS  := $(KCFLAGS)
endif

LDFLAGS := -nostdlib -z max-page-size=0x1000 -z noexecstack -T linker/x86_64.ld

OBJS := \
	$(BUILD)/requests.o \
	$(BUILD)/entry64.o \
	$(BUILD)/serial.o \
	$(BUILD)/fb.o \
	$(BUILD)/kbd.o \
	$(BUILD)/console.o \
	$(BUILD)/kprintf.o \
	$(BUILD)/string.o \
	$(BUILD)/pmm.o \
	$(BUILD)/execmap.o \
	$(BUILD)/idt.o \
	$(BUILD)/isr.o \
	$(BUILD)/panic.o \
	$(BUILD)/plugins.o \
	$(BUILD)/plugins_bridge.o \
	$(BUILD)/shell.o \
	$(BUILD)/shell_cxx.o \
	$(BUILD)/ata.o \
	$(BUILD)/tui.o \
	$(BUILD)/tui_cxx.o \
	$(BUILD)/cjk.o \
	$(BUILD)/canvas.o \
	$(BUILD)/vfs.o \
	$(BUILD)/app_top.o \
	$(BUILD)/app_fm.o \
	$(BUILD)/app_view.o \
	$(BUILD)/app_calc.o \
	$(BUILD)/app_settings.o \
	$(BUILD)/marketplace.o \
	$(BUILD)/lang.o \
	$(BUILD)/limine_blobs.o \
	$(BUILD)/installer.o \
	$(BUILD)/fat16.o \
	$(BUILD)/kernel_elf.o \
	$(BUILD)/installer_cxx.o \
	$(BUILD)/kmain.o

vpath %.c   boot/limine arch/x86/console arch/x86/io arch/x86/cpu arch/x86/block kernel/mm kernel/plugins kernel/shell kernel/tui kernel/panic kernel/installer kernel/lang kernel/vfs kernel/tui/apps lib/kstd
vpath %.cpp kernel kernel/console kernel/lib kernel/shell kernel/plugins kernel/tui kernel/installer
vpath %.S   boot/x86 arch/x86/cpu

.PHONY: all iso iso-install run check check-isa check-shell check-line check-tui check-lang check-ata check-installer font site clean

all: $(KERNEL)

font: $(FONT)

# sync README.md into the GitHub Pages embed copy (commit the result)
site:
	bash tools/sync-readme-embed.sh

$(FONT): third_party/terminus/ter-u16n.bdf tools/genfont.py
	python3 tools/genfont.py $< $@

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

# Limine BIOS stages embedded for the in-kernel installer (M5.3). The blob is
# generated, not checked in: it is ~2 MB of hex derived from gardua/limine.
$(BUILD)/limine_blobs.c: tools/embed_limine.py tools/mkdisk.sh \
                         third_party/limine/limine-bios.sys | $(BUILD)
	python3 tools/embed_limine.py $@

$(BUILD)/limine_blobs.o: $(BUILD)/limine_blobs.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/fb.o: $(FONT)

$(KERNEL): $(OBJS) linker/x86_64.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@echo "== linked: $@ =="

# Limine host tool (image installer), built from the vendored single source
$(LIMINE): third_party/limine/limine.c
	$(CC) -O2 -pipe -Wall -o $@ $<

PLUGIN      := build/plugin-hello.bpl
PLUGIN_OBJ  := build/plugin-hello.o
PLUGIN_ELF  := build/plugin-hello.elf
PLUGIN_BIN  := build/plugin-hello.bin
PLUGIN_SRC  := plugins/hello/hello.c
PLUGIN_CFLAGS := -ffreestanding -fno-builtin -fPIC -fno-stack-protector \
                 -fno-asynchronous-unwind-tables -mno-red-zone \
                 -mno-mmx -mno-sse -mno-80387 -mgeneral-regs-only \
                 $(MARCH) -Ikernel -O2 -g -std=gnu11

iso: $(ISO)

# Installer ISO: same sources, CONFIG entry point = installer wizard.
iso-install:
	bash tools/build-installer.sh

check-ata:
	bash tools/m52-ata-test.sh

check-installer:
	bash tools/m52-installer-test.sh

$(ISO): $(KERNEL) $(LIMINE) $(PLUGIN) $(BUILD)/marketplace.o $(EXTRA_DEPS) | $(BUILD)/plugins
	rm -rf $(ISOROOT)
	mkdir -p $(ISOROOT)/boot/limine $(ISOROOT)/boot/plugins
ifeq ($(INSTALLER),1)
	# Installer variant: the entry point is the wizard, and the kernel it
	# should install rides along as a second module. Without this the installer
	# would copy itself to the target disk, which then boots straight back into
	# the wizard.
	cp $(KERNEL) $(ISOROOT)/boot/basalt-install.elf
	cp build/basalt.elf $(ISOROOT)/boot/basalt.elf
	cp limine-installer.conf $(ISOROOT)/boot/limine/limine.conf
else
	cp $(KERNEL) $(ISOROOT)/boot/basalt.elf
	cp limine.conf $(ISOROOT)/boot/limine/limine.conf
endif
	cp third_party/limine/limine-bios-cd.bin third_party/limine/limine-bios.sys \
	   third_party/limine/limine-uefi-cd.bin $(ISOROOT)/boot/limine/
	cp $(PLUGIN) $(ISOROOT)/boot/plugins/hello.bpl
	xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
	    -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
	    -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
	    -efi-boot-part --efi-boot-image --protective-msdos-label \
	    $(ISOROOT) -o $@
	@echo "== iso: $@ =="

# Disk image version: limine bios-install on a copy of the ISO
$(BUILD)/basalt.img: $(ISO)
	cp $(ISO) $@
	$(LIMINE) bios-install $@
	@echo "== img: $@ =="

img: $(BUILD)/basalt.img

$(BUILD)/plugins:
	mkdir -p $@

run: $(ISO)
	$(QEMU) -M pc -m 256M -cdrom $(ISO) -no-reboot -no-shutdown

# Example plugin: compile as PIC, link at 0, strip to a flat binary, then wrap
# with the BSPL header. Every step keeps absolute relocations out of the blob.
$(PLUGIN_OBJ): $(PLUGIN_SRC) kernel/plugins/bplugin.h | $(BUILD)
	$(CC) $(PLUGIN_CFLAGS) -c $< -o $@

$(PLUGIN_ELF): $(PLUGIN_OBJ) plugins/hello/plugin.ld
	$(LD) -nostdlib -T plugins/hello/plugin.ld -o $@ $(PLUGIN_OBJ)

$(PLUGIN_BIN): $(PLUGIN_ELF)
	objcopy -O binary $< $@

$(PLUGIN): $(PLUGIN_BIN) tools/bplugin.py
	python3 tools/bplugin.py hello 0.2.0 $@ $(PLUGIN_BIN)

# marketplace: scan build/plugins/*.bpl and generate C arrays + JSON index
# Depends on $(PLUGIN) so it runs after the example plugin is built
$(BUILD)/marketplace.json $(BUILD)/marketplace.c: tools/marketplace.py $(PLUGIN) | $(BUILD)
	BASALT_BUILD_DIR=$(BUILD) python3 tools/marketplace.py

# ensure the example plugin is available under build/plugins/ for scanning
$(BUILD)/plugins/hello.bpl: $(PLUGIN) | $(BUILD)/plugins
	cp $< $@

marketplace.o: $(BUILD)/marketplace.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

# Guard against post-baseline instructions sneaking in from a distro compiler
# default (BMI2 broke CI once: shrx -> #UD on QEMU's default CPU). Plugins run
# on the same CPU, so scan the example plugin ELF too.
check-isa: $(KERNEL) $(PLUGIN_ELF)
	@for f in $(KERNEL) $(PLUGIN_ELF); do \
	    if objdump -d $$f | grep -Eq '\b(shrx|shlx|sarx|bzhi|mulx|pdep|pext)\b'; then \
	        echo "CHECK FAILED: BMI2/post-baseline instructions in $$f"; exit 1; \
	    fi; \
	done
	@echo "CHECK PASSED: kernel and plugin target baseline x86-64 (no BMI2)"

# headless smoke test: pass if the boot log reaches the shell banner
# (25s: QEMU + SeaBIOS occasionally needs >15s on a loaded host; a real hang
# still fails, just later). CI overrides CHECK_TIMEOUT for slow TCG runners.
CHECK_TIMEOUT ?= 45

check: $(ISO)
	@rm -f $(BUILD)/serial.log
	@timeout $(CHECK_TIMEOUT) $(QEMU) -M pc -m 256M -cdrom $(ISO) -display none \
	    -serial file:$(BUILD)/serial.log -no-reboot || true
	@grep -q "BasaltCore is ready" $(BUILD)/serial.log \
	    && grep -q "plugins" $(BUILD)/serial.log \
	    && grep -q "hello    : init done" $(BUILD)/serial.log \
	    && echo "CHECK PASSED: boot log on COM1" \
	    || { echo "CHECK FAILED (see $(BUILD)/serial.log)"; exit 1; }

# Interactive shell smoke test: Tab completion, history (Up), panic register dump.
check-shell: $(ISO)
	@bash tools/m2-shell-test.sh

# M3 line editor: arrows/Home/End/Delete, Ctrl chords, history and panic.
check-line: $(ISO)
	@bash tools/m3-shell-test.sh

# M5.1 full-screen TUI: panels, status bar, live data, clean exit.
check-tui: $(ISO)
	@bash tools/m51-tui-test.sh

# M5.3: the global lang command (panel layout, set, reject, TUI handover).
check-lang: $(ISO)
	@bash tools/lang-test.sh

clean:
	rm -rf $(BUILD) $(FONT)

-include $(OBJS:.o=.d)
