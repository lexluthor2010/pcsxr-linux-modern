AM_CPPFLAGS = -DLOCALE_DIR=\"${datadir}/locale/\" \
	-I$(top_srcdir)/include \
	-I$(top_srcdir)/libpcsxcore/libchdr/include \
	-I$(top_srcdir)/libpcsxcore/libchdr/deps/lzma-26.02/include \
	$(ZSTD_CFLAGS) \
	-DCHDR_SYSTEM_ZLIB \
	-DCHDR_SYSTEM_ZSTD \
	-DWANT_RAW_DATA_SECTOR=1 \
	-DWANT_SUBCODE=1 \
	-DVERIFY_BLOCK_CRC=1

noinst_LIBRARIES = libpcsxcore.a

libpcsxcore_a_SOURCES = \
	psxbios.c	\
	cdrom.c	\
	psxcounters.c	\
	psxdma.c	\
	disr3000a.c	\
	gpu.c	\
	gpu.h	\
	spu.c	\
	sio.c	\
	psxhw.c	\
	mdec.c	\
	psxmem.c	\
	misc.c	\
	plugins.c	\
	decode_xa.c	\
	r3000a.c	\
	psxinterpreter.c	\
	gte.c	\
	psxhle.c	\
	cdrom.h \
	coff.h \
	debug.c \
	debug.h \
	decode_xa.h \
	ecm.h \
	gte.h \
	mdec.h \
	misc.h \
	plugins.h \
	psemu_plugin_defs.h \
	psxbios.h \
	psxcommon.c \
	psxcommon.h \
	psxcounters.h \
	psxdma.h \
	psxhle.h \
	psxhw.h \
	psxmem.h \
	r3000a.h \
	sio.h \
	sjisfont.h \
	spu.h \
	system.h \
	cdriso.c \
	cdriso.h \
	cheat.c \
	cheat.h \
	socket.c \
	socket.h \
	ppf.c \
	ppf.h

# libchdr: CHD reader and codecs
libpcsxcore_a_SOURCES += \
	libchdr/src/libchdr_bitstream.c \
	libchdr/src/libchdr_cdrom.c \
	libchdr/src/libchdr_chd.c \
	libchdr/src/libchdr_codec_cdfl.c \
	libchdr/src/libchdr_codec_cdlz.c \
	libchdr/src/libchdr_codec_cdzl.c \
	libchdr/src/libchdr_codec_cdzs.c \
	libchdr/src/libchdr_codec_flac.c \
	libchdr/src/libchdr_codec_huff.c \
	libchdr/src/libchdr_codec_lzma.c \
	libchdr/src/libchdr_codec_zlib.c \
	libchdr/src/libchdr_codec_zstd.c \
	libchdr/src/libchdr_flac.c \
	libchdr/src/libchdr_huffman.c \
	libchdr/deps/lzma-26.02/src/LzmaDec.c \
	libchdr/include/dr_libs/dr_flac.h \
	libchdr/include/libchdr/bitstream.h \
	libchdr/include/libchdr/cdrom.h \
	libchdr/include/libchdr/chdconfig.h \
	libchdr/include/libchdr/chd.h \
	libchdr/include/libchdr/coretypes.h \
	libchdr/include/libchdr/flac.h \
	libchdr/include/libchdr/huffman.h \
	libchdr/include/libchdr/macros.h \
	libchdr/src/codec_cdfl.h \
	libchdr/src/codec_cdlz.h \
	libchdr/src/codec_cdzl.h \
	libchdr/src/codec_cdzs.h \
	libchdr/src/codec_flac.h \
	libchdr/src/codec_huff.h \
	libchdr/src/codec_lzma.h \
	libchdr/src/codec_zlib.h \
	libchdr/src/codec_zstd.h \
	libchdr/deps/lzma-26.02/include/LzmaDec.h \
	libchdr/deps/lzma-26.02/include/real/7zTypes.h \
	libchdr/deps/lzma-26.02/include/real/LzmaDec.h

if ARCH_X86_64
libpcsxcore_a_SOURCES += \
	ix86_64/iGte.h		\
	ix86_64/iR3000A-64.c	\
	ix86_64/ix86-64.c	\
	ix86_64/ix86-64.h	\
	ix86_64/ix86_cpudetect.c	\
	ix86_64/ix86_fpu.c	\
	ix86_64/ix86_3dnow.c	\
	ix86_64/ix86_mmx.c	\
	ix86_64/ix86_sse.c
else		
if ARCH_X86
libpcsxcore_a_SOURCES += \
	ix86/iGte.h	\
	ix86/iR3000A.c	\
	ix86/ix86.c	\
	ix86/ix86.h
endif
endif

if ARCH_PPC
libpcsxcore_a_SOURCES += \
	ppc/pGte.h	\
	ppc/pR3000A.c	\
	ppc/ppc.c	\
	ppc/ppc.h	\
	ppc/ppc_mnemonics.h	\
	ppc/reguse.c	\
	ppc/reguse.h
libpcsxcore_a_CCASFLAGS = -x assembler-with-cpp -mregnames -D__POWERPC__
endif

# Files required to distribute the bundled libchdr and LZMA sources.
EXTRA_DIST = \
	libchdr/README.md \
	libchdr/LICENSE.txt \
	libchdr/deps/lzma-26.02/LICENSE \
	libchdr/deps/lzma-26.02/CMakeLists.txt \
	libchdr/deps/lzma-26.02/src/real/LzmaDec.c \
	libchdr/deps/lzma-26.02/Asm/arm64/7zAsm.S \
	libchdr/deps/lzma-26.02/Asm/arm64/LzmaDecOpt.S \
	libchdr/deps/lzma-26.02/Asm/x86/7zAsm.asm \
	libchdr/deps/lzma-26.02/Asm/x86/LzmaDecOpt.asm \
	libchdr/src/link.T
