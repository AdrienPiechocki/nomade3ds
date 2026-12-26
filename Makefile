# Nomade3DS : « make » (devkitARM) ou « make docker ».
ifeq ($(MAKECMDGOALS),docker)
docker:
	docker run --rm -u $(shell id -u):$(shell id -g) -v "$(CURDIR)":/src -w /src devkitpro/devkitarm make
.PHONY: docker
else

ifeq ($(strip $(DEVKITARM)),)
$(error "DEVKITARM n'est pas défini : installez devkitPro (3ds-dev) ou lancez « make docker »")
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := nomade3ds
BUILD       := build
SOURCES     := source/core source/ui source/platform/3ds third_party/quickjs
ROMFS       := romfs
APP_TITLE   := Nomade3DS
APP_DESCRIPTION := Lightweight web browser
APP_AUTHOR  := Nomade

ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS  := -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH) $(INCLUDE) -D__3DS__
CXXFLAGS := $(CFLAGS) -fno-rtti -std=gnu++17
ASFLAGS := -g $(ARCH)
LDFLAGS  = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS    := -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lgif -lpng -ljpeg -lz -lctru -lm
LIBDIRS := $(CTRULIB) $(PORTLIBS)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)
CPPFILES       := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
export LD      := $(CXX)
export CFILES  := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
export OFILES  := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export INCLUDE := $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD) -I$(CURDIR)/third_party/quickjs -I$(CURDIR)/third_party/nanosvg
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_ICON := $(TOPDIR)/meta/icon.png
export _3DSXDEPS := $(OUTPUT).smdh
export _3DSXFLAGS += --smdh=$(OUTPUT).smdh --romfs=$(CURDIR)/$(ROMFS)

.PHONY: all clean
all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
$(BUILD):
	@mkdir -p $@
clean:
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).elf $(TARGET).cia

else

$(OUTPUT).3dsx: $(OUTPUT).elf $(_3DSXDEPS)
$(OUTPUT).elf: $(OFILES)
# Moteur JavaScript : code repris tel quel (int32_t est un « long » sur ARM).
$(CFILES:.c=.o): CFLAGS += -w -D_GNU_SOURCE -Wno-incompatible-pointer-types

-include $(DEPSDIR)/*.d

endif
endif
