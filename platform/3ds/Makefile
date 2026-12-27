# Metroid Fusion 3DS. Needs devkitPro (devkitARM, libctru, citro2d, citro3d)
# and Python 3; no ROM: the game data is read from the player's own ROM.
#
#   make -j8 [REGION=us|eu] [FORCE_OLD3DS=1]
#
# FORCE_OLD3DS=1 makes a New 3DS run with the Old 3DS's clock and cores.
ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO is not set)
endif
DEVKITARM ?= $(DEVKITPRO)/devkitARM

REGION       ?= us
FORCE_OLD3DS ?= 0
VERSION      ?= 0.0.13
TITLE        ?= MF TESTE 13
ROOT         := ../..
BUILD        := build/$(REGION)$(if $(filter 1,$(FORCE_OLD3DS)),-old)$(SUFFIX)
TARGET       := mf3ds-$(REGION)$(if $(filter 1,$(FORCE_OLD3DS)),-old)$(SUFFIX)
PYTHON       ?= python3

CC       := $(DEVKITARM)/bin/arm-none-eabi-gcc
TOOLS    := $(DEVKITPRO)/tools/bin
ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
COMMON   := -O2 -g -ffunction-sections -fdata-sections -mword-relocations $(ARCH) -MMD -MP
UREGION  := $(if $(filter eu,$(REGION)),EU,US)
SHA1     := $(shell cut -c1-40 $(ROOT)/mf_$(REGION).sha1 | tr A-F a-f)

# Game code, as the CMake build compiles it (see CMakeLists.txt). -fshort-enums
# is the ARM EABI's default here, but the game's structs were laid out by
# agbcc, whose enums are ints like on the other native builds.
GAMEFLAGS := $(COMMON) -std=gnu11 -nostdinc -fno-strict-aliasing -fwrapv -fcommon -funsigned-char \
	-fno-short-enums -w -Wno-incompatible-pointer-types -Wno-int-conversion -Wno-return-mismatch \
	-DPLATFORM_PC -DREGION_$(UREGION)
PORTFLAGS := $(COMMON) -std=gnu11 -Wall -Wextra -Wno-unused-parameter \
	-D__3DS__ -DMF_ROM_SHA1='"$(SHA1)"' -DMF_ROM_REGION_NAME='"$(UREGION)"' -DMF_VERSION='"$(VERSION)"' \
	-I$(ROOT)/port/include -I$(DEVKITPRO)/libctru/include $(if $(filter 1,$(FORCE_OLD3DS)),-DPORT_FORCE_OLD3DS) $(EXTRA)
PPUFLAGS  := $(COMMON) -std=gnu11 -Wall -Wno-unused-function -Wno-unknown-pragmas -Wno-unused-variable \
	-D__3DS__ -DMZM_3DS -Ippu/include -I$(DEVKITPRO)/libctru/include
GPUFLAGS  := $(COMMON) -std=gnu11 -Wall -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
	-Wno-unused-but-set-variable -Wno-implicit-function-declaration -D__3DS__ -include gpu/mf_shim.h -Igpu -I$(BUILD)/shaders \
	-I$(DEVKITPRO)/libctru/include
LDFLAGS   := -specs=$(BUILD)/mf3ds.specs -g $(ARCH) -Wl,--gc-sections -Wl,--no-enum-size-warning -Wl,-Map,$(BUILD)/mf3ds.map
LIBS      := -L$(DEVKITPRO)/libctru/lib -lcitro2d -lcitro3d -lctru -lm

rwildcard = $(foreach d,$(wildcard $(1:=/*)),$(call rwildcard,$d,$2) $(filter $(subst *,%,$2),$d))

# Written by tools/port/gen_assets.py: every file with ROM data, zero-filled.
GEN      := $(BUILD)/gen
DATA_LST := $(BUILD)/data.mk
-include $(DATA_LST)

GAME_ALL := $(filter-out $(ROOT)/src/status_screen.c,$(call rwildcard,$(ROOT)/src,*.c))
GAME_SRC := $(filter-out $(DATA_FROM),$(GAME_ALL))
DECOMP   := $(call rwildcard,$(ROOT)/port/decomp,*.c) $(wildcard $(ROOT)/port/game/*.c)
PORT_SRC := $(addprefix $(ROOT)/port/src/,assets.c sha1.c gba_mem.c dma.c bios.c apu.c frame.c main.c warp.c \
	widescreen.c savestate.c extras.c bottom_screen.c) $(wildcard source/*.c)
PPU_SRC  := $(wildcard ppu/src/*.c)
GPU_SRC  := $(wildcard gpu/*.c)

obj = $(patsubst %.c,$(BUILD)/obj/%.o,$(subst $(ROOT)/,root/,$(1)))
GAME_OBJ := $(call obj,$(GAME_SRC))
DECOMP_OBJ := $(call obj,$(DECOMP))
PORT_OBJ := $(call obj,$(PORT_SRC))
PPU_OBJ  := $(call obj,$(PPU_SRC))
GPU_OBJ  := $(call obj,$(GPU_SRC)) $(BUILD)/shaders/tilequad.shbin.o
DATA_OBJ := $(patsubst $(GEN)/%.c,$(BUILD)/obj/gen/%.o,$(DATA_SRC))
OBJS     := $(GAME_OBJ) $(DECOMP_OBJ) $(PORT_OBJ) $(PPU_OBJ) $(GPU_OBJ) $(DATA_OBJ)

# What a save state depends on (see mf3ds.ld, which has the same list): the
# state gets an id made from these objects, and only loads where it is the same.
STATE_OBJ := $(GAME_OBJ) $(call obj,$(call rwildcard,$(ROOT)/port/decomp,*.c)) $(call obj,$(addprefix $(ROOT)/port/game/,audio_engine.c \
	linker_glue.c ram_native.c ram_symbols.c region_tables.c sound_data.c)) \
	$(call obj,$(addprefix $(ROOT)/port/src/,gba_mem.c dma.c bios.c apu.c)) $(DATA_OBJ)

.PHONY: all clean
all: $(TARGET).3dsx

$(DATA_LST): $(ROOT)/database.json $(ROOT)/tools/port/gen_assets.py tools/data_list.py
	@mkdir -p $(BUILD)
	@$(PYTHON) tools/data_list.py $(ROOT) $(GEN) $(REGION) $(CC) > $@.tmp && mv $@.tmp $@

$(GAME_OBJ): $(BUILD)/obj/root/%.o: $(ROOT)/%.c
	@mkdir -p $(@D)
	@echo "CC $*"
	@$(CC) $(GAMEFLAGS) -I$(ROOT)/include -I$(ROOT)/port/decomp -include $(ROOT)/include/port/prototypes.h -c $< -o $@
$(DECOMP_OBJ): $(BUILD)/obj/root/%.o: $(ROOT)/%.c
	@mkdir -p $(@D)
	@echo "CC $*"
	@$(CC) $(GAMEFLAGS) -DPORT_DMA_C_ARITHMETIC -I$(ROOT)/include -I$(ROOT)/port/decomp \
		-include $(ROOT)/include/port/prototypes.h -c $< -o $@
$(DATA_OBJ): $(BUILD)/obj/gen/%.o: $(GEN)/%.c
	@mkdir -p $(@D)
	@$(CC) $(GAMEFLAGS) -Dconst= -c $< -o $@
$(filter $(BUILD)/obj/root/%,$(PORT_OBJ)): $(BUILD)/obj/root/%.o: $(ROOT)/%.c
	@mkdir -p $(@D)
	@echo "CC $*"
	@$(CC) $(PORTFLAGS) -c $< -o $@
$(filter-out $(BUILD)/obj/root/%,$(PORT_OBJ)): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(@D)
	@echo "CC $*"
	@$(CC) $(PORTFLAGS) -c $< -o $@
$(PPU_OBJ): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(@D)
	@echo "CC $*"
	@$(CC) $(PPUFLAGS) -c $< -o $@

$(call obj,$(GPU_SRC)): $(BUILD)/obj/%.o: %.c
	@mkdir -p $(@D)
	@echo "CC $*"
	@$(CC) $(GPUFLAGS) -c $< -o $@
$(BUILD)/obj/gpu/port_gpu_renderer.o: $(BUILD)/shaders/tilequad.shbin.o
$(BUILD)/shaders/%.shbin.o: gpu/%.v.pica
	@mkdir -p $(@D)
	@echo "SHADER $*"
	@$(TOOLS)/picasso -o $(BUILD)/shaders/$*.shbin $<
	@cd $(@D) && $(TOOLS)/bin2s -a 4 -H $*_shbin.h $*.shbin > $*.shbin.s
	@$(CC) $(ARCH) -c $(@D)/$*.shbin.s -o $@

$(BUILD)/state_id.o: $(STATE_OBJ) mf3ds.ld tools/state_id.py
	$(file >$(BUILD)/state.rsp,$(STATE_OBJ))
	@$(PYTHON) tools/state_id.py $(DEVKITARM)/bin/arm-none-eabi-objcopy mf3ds.ld $(BUILD)/state.rsp $(BUILD) > $(BUILD)/state_id.c
	@$(CC) $(PORTFLAGS) -c $(BUILD)/state_id.c -o $@

$(BUILD)/mf3ds.elf: $(OBJS) $(BUILD)/state_id.o mf3ds.ld
	@echo "LD $@"
	$(file >$(BUILD)/objects.rsp,$(OBJS) $(BUILD)/state_id.o)
	@sed 's#3dsx.ld%s#$(CURDIR)/mf3ds.ld#' $(DEVKITARM)/arm-none-eabi/lib/3dsx.specs > $(BUILD)/mf3ds.specs
	@$(CC) $(LDFLAGS) @$(BUILD)/objects.rsp $(LIBS) -o $@
	@$(DEVKITARM)/bin/arm-none-eabi-size $@

$(TARGET).3dsx: $(BUILD)/mf3ds.elf
	@$(TOOLS)/smdhtool --create "$(TITLE)" "Metroid Fusion 3DS $(VERSION)" "Nerqs, kalasyan, tinaut1986, metroidret" \
		$(DEVKITPRO)/libctru/default_icon.png $(BUILD)/mf3ds.smdh
	@$(TOOLS)/3dsxtool $< $@ --smdh=$(BUILD)/mf3ds.smdh
	@echo "$@"

clean:
	rm -rf build mf3ds-*.3dsx

$(OBJS): Makefile

-include $(OBJS:.o=.d)
