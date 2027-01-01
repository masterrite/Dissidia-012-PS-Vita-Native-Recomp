TARGET = D012MATH
OBJS = main.o
CFLAGS = -O2 -G0 -Wall -Wextra
LIBS = -lz -lpsppower
BUILD_PRX = 1
PSP_FW_VERSION = 660
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = D012 maths
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
