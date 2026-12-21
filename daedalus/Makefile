TARGET = Daedalus

DAED_MAIN_FILES =	Source/dcmain.o \
					Source/ConfigOptions.o \
					Source/StdAfx.o

DAED_DEBUG_FILES =	Source/Debug/DBGConsoleDC.o \
					Source/Debug/DaedalusAssertDC.o \
					Source/Debug/Dump.o

DAED_CORE_FILES =	Source/Core/CPU.o \
					Source/Core/DMA.o \
					Source/Core/Interrupts.o \
					Source/Core/Memory.o \
					Source/Core/PIF.o \
					Source/Core/R4300.o \
					Source/Core/R4300_Regs.o \
					Source/Core/Registers.o \
					Source/Core/ROM.o \
					Source/Core/RomSettings.o \
					Source/Core/ROMBuffer.o \
					Source/Core/RSP.o \
					Source/Core/RSP_HLE.o

DAED_INTERFACE_FILES =	Source/Interface/RomDB.o

DAED_INPUT_FILES =		Source/Input/InputManagerDC.o

DAED_DYNREC_FILES =		Source/DynaRec/AssemblyUtilsDC.o \
						Source/DynaRec/AssemblyWriterDC.o \
						Source/DynaRec/BranchType.o \
						Source/DynaRec/CodeBufferManagerDC.o \
						Source/DynaRec/CodeGeneratorDC.o \
						Source/DynaRec/DynarecTargetDC.o \
						Source/Dynarec/Fragment.o \
						Source/Dynarec/FragmentCache.o \
						Source/Dynarec/IndirectExitMap.o \
						Source/Dynarec/N64RegisterCacheDC.o \
						Source/Dynarec/StaticAnalysis.o \
						Source/Dynarec/TraceRecorder.o

DAED_UTILITY_FILES_DEBUG = Source/Utility/PrintOpCode.o 
						
DAED_UTILITY_FILES =	Source/Utility/Profiler.o \
						Source/Utility/ROMFile.o \
						Source/Utility/ROMFileCache.o \
						Source/Utility/ROMFileCompressed.o \
						Source/Utility/ROMFileUncompressed.o \
						Source/Utility/IniFile.o

DAEDCOMMON_FILES =	../DaedCommon/Source/daedalus_crc32.o \
					../DaedCommon/Source/DaedHash.o \
					../DaedCommon/Source/DaedIODC.o \
					../DaedCommon/Source/DaedStream.o \
					../DaedCommon/Source/DaedThreadDC.o \
					../DaedCommon/Source/DaedTimingDC.o \
					../DaedCommon/Source/DSPrintf.o

DAED_GFX_MATH    =	Source/PVRGraphics/math/matrix.o \
					Source/PVRGraphics/math/vector2.o \
					Source/PVRGraphics/math/vector3.o \
					Source/PVRGraphics/math/plane.o

DAED_GFX_FILES =	Source/PVRGraphics/ConvertImage16.o \
					Source/PVRGraphics/Texture.o \
					Source/PVRGraphics/NativeTexture.o \
					Source/PVRGraphics/TextureCache.o \
					Source/PVRGraphics/PVRRenderer.o \
					Source/PVRGraphics/DaedalusGraphics.o \
					Source/PVRGraphics/RDP.o \
					Source/PVRGraphics/DLParser.o


ADDITIONAL_DEBUG_OBJS = $(DAED_UTILITY_FILES_DEBUG)
CORE_OBJS = $(DAED_MAIN_FILES) $(DAED_DEBUG_FILES) $(DAED_CORE_FILES) $(DAED_INTERFACE_FILES) $(DAED_INPUT_FILES) $(DAED_UTILITY_FILES) $(DAEDCOMMON_FILES) $(DAED_GFX_MATH) $(DAED_GFX_FILES)

RELEASE_OBJS		= $(CORE_OBJS)
DEBUG_DLIST_OBJS	= $(CORE_OBJS) Source/PSPGraphics/DisplayListDebugger.o
DEBUG_OBJS			= $(CORE_OBJS) $(ADDITIONAL_DEBUG_OBJS)

DEBUG_CFLAGS		= -O2 -Wall -DDAEDALUS_DC -DDAEDALUS_RELEASE_BUILD -ml -m4-single-only -fno-builtin -fno-strict-aliasing -fomit-frame-pointer -fno-optimize-sibling-calls -D_arch_dreamcast
PROFILE_CFLAGS		= -O2 -Wall -DDAEDALUS_DC -DDAEDALUS_RELEASE_BUILD -ml -m4-single-only -fno-builtin -fno-strict-aliasing -fomit-frame-pointer -fno-optimize-sibling-calls -D_arch_dreamcast -DNDEBUG -DDAEDALUS_ENABLE_PROFILING
RELEASE_CFLAGS		= -O2 -Wall -DDAEDALUS_DC -DDAEDALUS_RELEASE_BUILD -ml -m4-single-only -fno-builtin -fno-strict-aliasing -fomit-frame-pointer -fno-optimize-sibling-calls -D_arch_dreamcast -DNDEBUG
DEBUG_DLIST_CFLAGS	= $(RELEASE_CFLAGS) -DDAEDALUS_DEBUG_DISPLAYLIST
INCS 				=  -I"D:/dc/kos/kos/include"  -I"D:/dc/kos/kos/addons/include"  -I"D:/dc/kos/kos/kernel/arch/dreamcast/include"  -I"D:/dc/kos/kos-ports/include"  -I"D:/dc/sh-elf/include" 
CXXFLAGS			= -fno-exceptions -fno-rtti -I"../DaedCommon/Include" -I"./Source" -I"../DaedCommon" $(INCS)

OBJS = $(RELEASE_OBJS)
CFLAGS = $(DEBUG_CFLAGS)
ASFLAGS =

INCDIR =
LIBDIR = 
LDFLAGS = 
LIBS = -L"D:/dc/kos/kos/lib/dreamcast" -L"D:/dc/kos/kos/addons/lib/dreamcast" -L"D:/dc/sh-elf/lib" -ml -m4-single-only -nostartfiles -nostdlib -Wl,-Ttext=0x8c010000 -Wl,--start-group -lkallisti -lc -lgcc -Wl,--end-group -lz -lk++ -lstdc++ -lgl -lpcx -lm -lkallisti -lconio -lgcc -lc  

$(TARGET): $(RELEASE_OBJS)	
	$(CXX) startup.o $(RELEASE_OBJS) -o "DaedalusDC.elf" $(LIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.cpp
	$(CXX) $(CFLAGS) $(CXXFLAGS) -c $< -o $@

clean:
	${RM} $(OBJS)

CC       = sh-elf-gcc
CXX      = sh-elf-g++ 
RM 	 = rm -f
