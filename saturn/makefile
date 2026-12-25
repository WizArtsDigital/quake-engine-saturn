# Quake Engine - Sega Saturn port: engine disc
# main.c is the Saturn side (Jo Engine). The q folder is id's engine core
# plus our Saturn files. Every .c file in q is built: new files there need
# no change to this makefile.

JO_COMPILE_WITH_VIDEO_MODULE = 0
JO_COMPILE_WITH_TGA_MODULE = 0
JO_COMPILE_WITH_AUDIO_MODULE = 0
JO_COMPILE_WITH_3D_MODULE = 0
JO_COMPILE_WITH_EFFECTS_MODULE = 0
JO_COMPILE_WITH_RAM_CARD_MODULE = 0
JO_GLOBAL_MEMORY_SIZE_FOR_MALLOC = 98304
JO_SCREEN_WIDTH = 704
JO_SCREEN_HEIGHT = 480
JO_DEBUG = 1
JO_GAME_TITLE = QUAKE ENGINE SATURN PORT
JO_GAME_VERSION = V0.002
JO_GAME_PERIPHERALS = JW

QUAKE_SRCS = $(wildcard q/*.c)

SRCS = main.c $(QUAKE_SRCS)
JO_ENGINE_SRC_DIR=../../jo_engine
COMPILER_DIR=../../Compiler
include $(COMPILER_DIR)/COMMON/jo_engine_makefile

# id's 1996 code needs its own compiler settings, not Jo Engine's.
QUAKE_OBJS = $(QUAKE_SRCS:.c=.o)
$(QUAKE_OBJS): CCFLAGS := -m2 -c -O2 -std=gnu89 -fcommon -fno-strict-aliasing -w \
	-DSATURN_PORT -DSATURN_NO_TEXELS -DSATURN_STREAM_BSP -DSATURN_RENDER \
	-Iq -idirafter $(COMPILER_DIR)/WINDOWS/sh-elf/include
$(QUAKE_OBJS): JO_ENGINE_OPTIMIZE :=
$(QUAKE_OBJS): _CCFLAGS :=
