TARGET = main

DAEDCOMMON_MAIN_FILES = Source/DaedThreadPSP.o

OBJS = $(DAEDCOMMON_MAIN_FILES)

LOCALINCDIR = ./Include
INCDIR =
CFLAGS = -O -G0 -Wall -DDAEDALUS_PSP
CXXFLAGS = -fno-exceptions -fno-rtti
ASFLAGS = 

LIBDIR =
LDFLAGS =
LIBS = -lpspgum -lpspgu -lm -lpsprtc -lpspusb -lpspusbstor

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Daedalus

PSPSDK=$(shell psp-config --pspsdk-path)
USE_PSPSDK_LIBC=1
include $(PSPSDK)/lib/build_local.mak
