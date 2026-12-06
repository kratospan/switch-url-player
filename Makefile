# Switch URL Player - devkitPro Makefile
# FFmpeg 7.1 static libs from switch-ffmpeg

export DEVKITPRO ?= /opt/devkitpro
export DEVKITA64 ?= $(DEVKITPRO)/devkitA64
export PATH := $(DEVKITA64)/bin:$(DEVKITPRO)/tools/bin:$(PATH)

LIBNX    := $(DEVKITPRO)/libnx
PORTLIBS := $(DEVKITPRO)/portlibs/switch

TARGET   := urlplayer
SOURCES  := source/main.c
OBJS     := $(SOURCES:.c=.o)

# ---- 编译参数 ----
ARCH     := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS   := -g -Wall -O2 -ffast-math $(ARCH) \
            -I$(PORTLIBS)/include -I$(LIBNX)/include \
            -D__SWITCH__ -D_GNU_SOURCE
CXXFLAGS := $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS  := $(ARCH)
LDFLAGS  := -fPIE -pie -L$(PORTLIBS)/lib -L$(LIBNX)/lib

# ---- 链接库 ----
# ffmpeg 静态库之间互相依赖，顺序很重要；后面跟系统依赖库
LIBS := -lavformat -lavcodec -lswscale -lswresample -lavutil \
        -lz -lbz2 -lmbedtls -lmbedcrypto -lmbedx509 \
        -lass -lfreetype -lfribidi -ldav1d \
        -lnx -lm

# ---- 规则 ----
all: $(TARGET).nro

%.o: %.c
	aarch64-none-elf-gcc $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJS)
	aarch64-none-elf-g++ $(LDFLAGS) $(OBJS) $(LIBS) -o $@

$(TARGET).nro: $(TARGET).elf
	elf2nro $< $@ --icon=icon.jpg

# 没有图标也能编译的后备规则
$(TARGET)-noicon.nro: $(TARGET).elf
	elf2nro $< $@

clean:
	rm -f $(OBJS) $(TARGET).elf $(TARGET).nro $(TARGET).nacp $(TARGET)-noicon.nro

.PHONY: all clean
