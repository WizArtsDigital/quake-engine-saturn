# Quake Engine - Sega Saturn port
# Headless PC test build of the engine core.
#
#   make            build build/quake_host
#   make clean      remove build output
#   make HEAP=...   set the engine heap in bytes (default 4718592 = 4.5 MB)
#
# Needs gcc and make. On Windows use MSYS2 or WSL. On Mac use Xcode tools.

CC      ?= gcc
HEAP    ?= 4718592
OUT     := build
# The engine core both builds share. The Saturn-only sat_* files stay out of this one.
SHARED  := ../saturn/q
TARGET  := $(OUT)/quake_host

# -fcommon: the 1996 code defines shared variables in headers.
# -fno-strict-aliasing: the 1996 code reuses memory as different types.
CFLAGS  := -O2 -g -std=gnu89 -fcommon -fno-strict-aliasing -w -MMD -MP \
           -I$(SHARED) -Isrc -DSATURN_PORT -DSATURN_HEAP_BYTES=$(HEAP)
LDLIBS  := -lm

SRC     := $(wildcard src/*.c) host/sys_host.c
CORE    := $(notdir $(filter-out $(SHARED)/sat_%,$(wildcard $(SHARED)/*.c)))
OBJ     := $(patsubst %.c,$(OUT)/%.o,$(SRC)) $(patsubst %.c,$(OUT)/core/%.o,$(CORE))

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDLIBS)

$(OUT)/core/%.o: $(SHARED)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(OUT)

-include $(OBJ:.o=.d)

.PHONY: all clean
