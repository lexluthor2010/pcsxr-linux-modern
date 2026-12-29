/***************************************************************************
 *   Copyright (C) 2007 PCSX-df Team                                       *
 *   Copyright (C) 2009 Wei Mingzhi                                        *
 *   Copyright (C) 2012 notaz                                              *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.           *
 ***************************************************************************/

#if !defined(_WIN32)
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _LARGEFILE_SOURCE
#define _LARGEFILE_SOURCE 1
#endif
#endif

#include "psxcommon.h"
#include "plugins.h"
#include "cdrom.h"
#include "cdriso.h"
#include "ppf.h"
#include "ecm.h"
#include <libchdr/chd.h>
#include <libchdr/cdrom.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#define strcasecmp _stricmp
#else
#include <sys/types.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include <zlib.h>

#ifdef ENABLE_CCDDA
#include "libavcodec/avcodec.h"
#include "libavutil/mathematics.h"
#include "libavformat/avformat.h"

#define INBUF_SIZE 4096
#define AUDIO_INBUF_SIZE INBUF_SIZE*4
#define AUDIO_REFILL_THRESH 4096
/*#ifndef AVCODEC_MAX_AUDIO_FRAME_SIZE
	#define 	AVCODEC_MAX_AUDIO_FRAME_SIZE   192000
#endif*/
#endif

unsigned int cdrIsoMultidiskCount;
unsigned int cdrIsoMultidiskSelect;

static FILE *cdHandle = NULL;

/* Native CHD image reader. */
static chd_file *chdHandle = NULL;
static const chd_header *chdHeader = NULL;
static unsigned char *chdHunkBuffer = NULL;
static uint32_t chdCachedHunk = UINT32_MAX;
static boolean chdActive = FALSE;
static uint64_t chdLeadout = 0;
static FILE *subHandle = NULL;

static boolean subChanMixed = FALSE;
static boolean subChanRaw = FALSE;
static boolean subChanMissing = FALSE;

static boolean multifile = FALSE;
static boolean isMode1ISO = FALSE; // TODO: use sector size/mode info from CUE also?

static unsigned char cdbuffer[CD_FRAMESIZE_RAW];
static unsigned char subbuffer[SUB_FRAMESIZE];

static boolean playing = FALSE;
static boolean cddaBigEndian = FALSE;
static unsigned int cddaCurPos = 0;

/* Frame offset into CD image where pregap data would be found if it was there.
 * If a game seeks there we must *not* return subchannel data since it's
 * not in the CD image, so that cdrom code can fake subchannel data instead.
 * XXX: there could be multiple pregaps but PSX dumps only have one? */
static unsigned int pregapOffset;

// compressed image stuff
static struct {
	unsigned char buff_raw[16][CD_FRAMESIZE_RAW];
	unsigned char buff_compressed[CD_FRAMESIZE_RAW * 16 + 100];
	unsigned int *index_table;
	unsigned int index_len;
	unsigned int block_shift;
	unsigned int current_block;
	unsigned int sector_in_blk;
} *compr_img;

int (*cdimg_read_func)(FILE *f, unsigned int base, void *dest, int sector);

char* CALLBACK CDR__getDriveLetter(void);
long CALLBACK CDR__configure(void);
long CALLBACK CDR__test(void);
void CALLBACK CDR__about(void);
int handlearchive(const char *isoname, s32* accurate_length);
static long CALLBACK ISOclose(void);
static uint64_t archive_entry_size_bytes = 0;
static int archive_read_failed = FALSE;
long CALLBACK CDR__setfilename(char *filename);
long CALLBACK CDR__getStatus(struct CdrStat *stat);

static void DecodeRawSubData(void);
static int is_ecm_filename(const char *isoname);
static int handleecm_ctx(const char *isoname, FILE *cdh,
                         ECMContext *ctx, s32 *accurate_length);
static int cdread_ecm_decode_standalone(FILE *f, unsigned int base,
                                        void *dest, int sector);
static void ecm_reset_context(ECMContext *ctx);
static ECMContext standalone_ecm_context;
static FILE *standalone_ecm_file;

struct trackinfo {
	enum {DATA=1, CDDA} type;
	u8 start[3];		// MSF-format
	u8 length[3];		// MSF-format
	FILE *handle;		// for multi-track images CDDA
	enum {NONE=0, BIN=1, CCDDA=2
#ifdef ENABLE_CCDDA1
		,MP3=AV_CODEC_ID_MP3, APE=AV_CODEC_ID_APE, FLAC=AV_CODEC_ID_FLAC
#endif
	} cddatype;	// BIN, WAV, MP3, APE
	void* decoded_buffer;
	u32	 len_decoded_buffer;
	char filepath[MAXPATHLEN];
	u32 start_offset; // byte offset from start of above file

	/* CUE-specific physical and logical track information. */
	u32 cue_file_index;
	u32 cue_file_base_lba;
	u32 cue_file_length;
	u32 cue_sector_size;
	u32 cue_index00_offset;
	u32 cue_index01_offset;
	u32 cue_index00_lba;
	u32 cue_index01_lba;
	boolean cue_index00_valid;
	boolean cue_index01_valid;

	/* CHD-specific physical and logical track information. */
	uint64_t chd_frame_offset;       /* Physical frame offset in the CHD. */
	uint64_t chd_logical_begin;      /* Logical start, including pregap. */
	uint64_t chd_logical_start;      /* Logical INDEX 01 position. */
	uint64_t chd_logical_end;        /* Exclusive logical end of track. */
	uint64_t chd_logical_data_end;   /* Exclusive end before GD-ROM PAD. */
	uint32_t chd_frames;
	uint32_t chd_pregap;
	uint32_t chd_postgap;
	boolean chd_pregap_stored;
	char chd_subtype[16];
	char chd_pgtype[16];
	char chd_pgsub[16];
	int chd_subtype_type;
	int chd_pgsub_type;
	ECMContext *ecm;
};

#define MAXTRACKS 100 /* How many tracks can a CD hold? */

static int numtracks = 0;
static struct trackinfo ti[MAXTRACKS];


/* Seekable ECM cache: temporary file or independent RAM blocks. */
static void ecm_cache_destroy(ECMCache *cache)
{
	size_t i;

	if (cache == NULL)
		return;

	if (cache->file != NULL)
		fclose(cache->file);

	if (cache->blocks != NULL) {
		for (i = 0; i < cache->block_count; i++)
			free(cache->blocks[i]);
		free(cache->blocks);
	}

	memset(cache, 0, sizeof(*cache));
}

/* Index file offsets use the platform's explicit 64-bit seek API. */
#ifdef _WIN32
#define ecm_file_seek(f, off, whence) _fseeki64((f), (__int64)(off), (whence))
#define ecm_file_tell(f) ((int64_t)_ftelli64(f))
#else
#define ecm_file_seek(f, off, whence) fseeko((f), (off_t)(off), (whence))
#define ecm_file_tell(f) ((int64_t)ftello(f))
#endif

static void ecm_index_destroy(ECMContext *ctx)
{
    if (ctx == NULL)
        return;
    free(ctx->index);
    ctx->index = NULL;
    ctx->index_count = 0;
    ctx->logical_size = 0;
}

static int ecm_cache_create(ECMCache *cache, size_t size)
{
#ifdef ENABLE_ECM_FULL
	size_t i;
#endif

	if (cache == NULL || size == 0)
		return -1;

	memset(cache, 0, sizeof(*cache));
	cache->size = size;

#ifdef ENABLE_ECM_FULL
	cache->block_count = 1 + (size - 1) / ECM_CACHE_BLOCK_SIZE;
	cache->blocks = calloc(cache->block_count, sizeof(*cache->blocks));
	if (cache->blocks == NULL)
		goto error;

	for (i = 0; i < cache->block_count; i++) {
		size_t remaining = size - i * ECM_CACHE_BLOCK_SIZE;
		size_t length = remaining < ECM_CACHE_BLOCK_SIZE
			? remaining : ECM_CACHE_BLOCK_SIZE;

		cache->blocks[i] = malloc(length);
		if (cache->blocks[i] == NULL)
			goto error;
	}
#else
	if (size > LONG_MAX)
		goto error;

	cache->file = tmpfile();
	if (cache->file == NULL)
		goto error;
#endif

	return 0;

error:
	ecm_cache_destroy(cache);
	return -1;
}

static int ecm_cache_seek(ECMCache *cache, size_t position)
{
	if (cache == NULL || position > cache->size)
		return -1;

#ifdef ENABLE_ECM_FULL
	if (cache->blocks == NULL)
		return -1;
	if (position < cache->size) {
		size_t index = position / ECM_CACHE_BLOCK_SIZE;
		if (index >= cache->block_count || cache->blocks[index] == NULL)
			return -1;
	}
#else
	if (cache->file == NULL ||
	    fseek(cache->file, (long)position, SEEK_SET) != 0)
		return -1;
#endif

	cache->position = position;
	return 0;
}

static int ecm_cache_transfer(ECMCache *cache, void *buffer,
                              size_t length, boolean writing)
{
	if (cache == NULL || buffer == NULL ||
	    cache->position > cache->size ||
	    length > cache->size - cache->position)
		return -1;

#ifdef ENABLE_ECM_FULL
	if (cache->blocks == NULL)
		return -1;

	while (length != 0) {
		size_t index = cache->position / ECM_CACHE_BLOCK_SIZE;
		size_t offset = cache->position % ECM_CACHE_BLOCK_SIZE;
		size_t count = ECM_CACHE_BLOCK_SIZE - offset;

		if (index >= cache->block_count || cache->blocks[index] == NULL)
			return -1;
		if (count > length)
			count = length;

		if (writing)
			memcpy(cache->blocks[index] + offset, buffer, count);
		else
			memcpy(buffer, cache->blocks[index] + offset, count);

		buffer = (unsigned char *)buffer + count;
		cache->position += count;
		length -= count;
	}
#else
	if (cache->file == NULL)
		return -1;

	{
		size_t transferred = writing
			? fwrite(buffer, 1, length, cache->file)
			: fread(buffer, 1, length, cache->file);

		cache->position += transferred;
		if (transferred != length)
			return -1;
	}
#endif

	return 0;
}

static int ecm_cache_read(ECMCache *cache, void *buffer, size_t length)
{
	return ecm_cache_transfer(cache, buffer, length, FALSE);
}

static int ecm_cache_write(ECMCache *cache, const void *buffer, size_t length)
{
	return ecm_cache_transfer(cache, (void *)buffer, length, TRUE);
}

static int ecm_cache_read_sector(ECMCache *cache, unsigned int base,
                                 void *dest, int sector)
{
	size_t offset;

	if (cache == NULL || dest == NULL || sector < 0 ||
	    base > cache->size ||
	    (size_t)sector >= (cache->size - base) / CD_FRAMESIZE_RAW)
		return -1;

	offset = (size_t)base + (size_t)sector * CD_FRAMESIZE_RAW;
	if (ecm_cache_seek(cache, offset) != 0 ||
	    ecm_cache_read(cache, dest, CD_FRAMESIZE_RAW) != 0)
		return -1;

	return CD_FRAMESIZE_RAW;
}

static int ecm_cache_flush(ECMCache *cache)
{
	if (cache == NULL)
		return -1;

#ifdef ENABLE_ECM_FULL
	return cache->blocks != NULL ? 0 : -1;
#else
	return cache->file != NULL ? fflush(cache->file) : -1;
#endif
}

static void clear_track_table(void)
{
	int i;

	for (i = 0; i < MAXTRACKS; i++) {
		if (ti[i].handle != NULL) {
			fclose(ti[i].handle);
			ti[i].handle = NULL;
		}

		free(ti[i].decoded_buffer);
		ti[i].decoded_buffer = NULL;

		if (ti[i].ecm != NULL) {
			ECMContext *ctx = ti[i].ecm;

			ti[i].ecm = NULL;
			if (ctx->refcount > 0)
				ctx->refcount--;

			if (ctx->refcount == 0) {
				ecm_cache_destroy(&ctx->decoded_cache);
				ecm_index_destroy(ctx);
				free(ctx);
			}
		}
	}

	memset(ti, 0, sizeof(ti));
	numtracks = 0;
}

/* Convert libchdr track metadata to the internal PCSXR track type. */
static int chd_track_type(const char *type, int *result)
{
	if (strcmp(type, "AUDIO") == 0) {
		*result = CDDA;
		return 0;
	}

	if (strcmp(type, "MODE1") == 0 ||
	    strcmp(type, "MODE1_RAW") == 0 ||
	    strcmp(type, "MODE2") == 0 ||
	    strcmp(type, "MODE2_FORM1") == 0 ||
	    strcmp(type, "MODE2_FORM2") == 0 ||
	    strcmp(type, "MODE2_FORM_MIX") == 0 ||
	    strcmp(type, "MODE2_RAW") == 0) {
		*result = DATA;
		return 0;
	}

	return -1;
}

/* Validate CHD subcode metadata. */
static int chd_subcode_type(const char *type)
{
	if (strcmp(type, "NONE") == 0)
		return CD_SUB_NONE;
	if (strcmp(type, "RW") == 0)
		return CD_SUB_NORMAL;
	if (strcmp(type, "RW_RAW") == 0)
		return CD_SUB_RAW;

	return -1;
}

// get a sector from a msf-array
unsigned int msf2sec(const void *ptr) {
	const unsigned char *msf = ptr;
	return ((msf[0] * 60 + msf[1]) * 75) + msf[2];
}

void sec2msf(unsigned int s, void *ptr) {
	unsigned char *msf = ptr;
	msf[0] = s / 75 / 60;
	s = s - msf[0] * 75 * 60;
	msf[1] = s / 75;
	s = s - msf[1] * 75;
	msf[2] = s;
}


/* Build the internal track table from CHD CD metadata. */
static int chd_parse_metadata(void)
{
	uint64_t physical_offset = 0;
	uint64_t logical_cursor = 0;
	uint64_t physical_frames;
	unsigned int i;
	uint32_t selected_metadata_tag = 0;
	static const uint32_t metadata_tags[] = {
		CDROM_TRACK_METADATA2_TAG,
		CDROM_TRACK_METADATA_TAG,
		GDROM_OLD_METADATA_TAG,
		GDROM_TRACK_METADATA_TAG
	};
	unsigned int metadata_tag_count =
		sizeof(metadata_tags) / sizeof(metadata_tags[0]);

	if (chdHandle == NULL || chdHeader == NULL ||
	    chdHeader->logicalbytes % CD_FRAME_SIZE != 0)
		return -1;

	physical_frames = chdHeader->logicalbytes / CD_FRAME_SIZE;
	clear_track_table();

	for (i = 0; i < MAXTRACKS - 1; i++) {
		char metadata[256];
		char type[16] = "";
		char subtype[16] = "";
		char pgtype[16] = "NONE";
		char pgsub[16] = "NONE";
		uint32_t resultlen = 0;
		uint32_t resulttag = 0;
		uint8_t resultflags = 0;
		int track_number = 0;
		int frames = 0;
		int padframes = 0;
		int pregap = 0;
		int postgap = 0;
		int track_type;
		int subcode_type;
		int pgsub_type;
		int parsed;
		chd_error err;
		uint64_t pregap_in_file;
		uint64_t track_end;
		uint64_t padded_frames;
		struct trackinfo *track = &ti[i + 1];

		memset(metadata, 0, sizeof(metadata));
		resultlen = 0;

		if (selected_metadata_tag == 0) {
			unsigned int tag_index;

			for (tag_index = 0;
			     tag_index < metadata_tag_count; tag_index++) {
				err = chd_get_metadata(chdHandle,
					metadata_tags[tag_index], i,
					metadata, sizeof(metadata) - 1,
					&resultlen, &resulttag, &resultflags);

				if (err == CHDERR_NONE) {
					selected_metadata_tag =
						metadata_tags[tag_index];
					break;
				}
				if (err != CHDERR_METADATA_NOT_FOUND)
					return -1;
			}

			if (selected_metadata_tag == 0)
				break;
		}
		else {
			err = chd_get_metadata(chdHandle,
				selected_metadata_tag, i,
				metadata, sizeof(metadata) - 1,
				&resultlen, &resulttag, &resultflags);

			if (err == CHDERR_METADATA_NOT_FOUND) {
				unsigned int tag_index;

				for (tag_index = 0;
				     tag_index < metadata_tag_count; tag_index++) {
					char alternate[256];
					uint32_t alternate_len = 0;

					if (metadata_tags[tag_index] ==
					    selected_metadata_tag)
						continue;

					err = chd_get_metadata(chdHandle,
						metadata_tags[tag_index], i,
						alternate, sizeof(alternate) - 1,
						&alternate_len, NULL, NULL);

					if (err == CHDERR_NONE)
						return -1;
					if (err != CHDERR_METADATA_NOT_FOUND)
						return -1;
				}
				break;
			}
			if (err != CHDERR_NONE)
				return -1;
		}

		{
			unsigned int tag_index;

			for (tag_index = 0;
			     tag_index < metadata_tag_count; tag_index++) {
				char alternate[256];
				uint32_t alternate_len = 0;

				if (metadata_tags[tag_index] ==
				    selected_metadata_tag)
					continue;

				err = chd_get_metadata(chdHandle,
					metadata_tags[tag_index], i,
					alternate, sizeof(alternate) - 1,
					&alternate_len, NULL, NULL);

				if (err == CHDERR_NONE)
					return -1;
				if (err != CHDERR_METADATA_NOT_FOUND)
					return -1;
			}
		}

		if (resultlen >= sizeof(metadata))
			return -1;
		metadata[resultlen] = '\0';

		if (selected_metadata_tag == GDROM_OLD_METADATA_TAG ||
		    selected_metadata_tag == GDROM_TRACK_METADATA_TAG) {
			parsed = sscanf(metadata,
				"TRACK:%d TYPE:%15s SUBTYPE:%15s FRAMES:%d "
				"PAD:%d PREGAP:%d PGTYPE:%15s PGSUB:%15s POSTGAP:%d",
				&track_number, type, subtype, &frames,
				&padframes, &pregap, pgtype, pgsub, &postgap);

			if (parsed != 9)
				return -1;
		}
		else if (selected_metadata_tag == CDROM_TRACK_METADATA2_TAG) {
			parsed = sscanf(metadata,
				"TRACK:%d TYPE:%15s SUBTYPE:%15s FRAMES:%d "
				"PREGAP:%d PGTYPE:%15s PGSUB:%15s POSTGAP:%d",
				&track_number, type, subtype, &frames,
				&pregap, pgtype, pgsub, &postgap);

			if (parsed != 8)
				return -1;
		}
		else {
			parsed = sscanf(metadata,
				"TRACK:%d TYPE:%15s SUBTYPE:%15s FRAMES:%d",
				&track_number, type, subtype, &frames);

			if (parsed != 4)
				return -1;
		}

		if (track_number != (int)i + 1 ||
		    frames <= 0 || padframes < 0 ||
		    pregap < 0 || postgap < 0)
			return -1;

		if (chd_track_type(type, &track_type) != 0)
			return -1;

		subcode_type = chd_subcode_type(subtype);
		pgsub_type = chd_subcode_type(pgsub);
		if (subcode_type < 0 || pgsub_type < 0)
			return -1;

		if (strcmp(pgtype, "NONE") != 0) {
			const char *pregap_type =
				(pgtype[0] == 'V') ? pgtype + 1 : pgtype;
			int pregap_track_type;

			if (chd_track_type(pregap_type,
			                   &pregap_track_type) != 0)
				return -1;
		}

		pregap_in_file =
			(pregap > 0 && pgtype[0] == 'V') ? (uint64_t)pregap : 0;

		if (physical_offset > physical_frames ||
		    (uint64_t)frames > physical_frames - physical_offset)
			return -1;

		padded_frames =
			((uint64_t)frames + CD_TRACK_PADDING - 1) /
			CD_TRACK_PADDING * CD_TRACK_PADDING;

		if (padded_frames > physical_frames - physical_offset)
			return -1;

		if (pregap_in_file > (uint64_t)frames ||
		    (uint64_t)padframes >
			(uint64_t)frames - pregap_in_file ||
		    logical_cursor > UINT64_MAX - (uint64_t)pregap)
			return -1;

		track_end = logical_cursor + (uint64_t)pregap;

		if (track_end > UINT64_MAX -
		    ((uint64_t)frames - pregap_in_file))
			return -1;

		memset(track, 0, sizeof(*track));
		track->type = track_type;
		track->chd_frame_offset = physical_offset;
		track->chd_logical_begin = logical_cursor;
		track->chd_logical_start = track_end;
		track->chd_logical_end =
			track_end + (uint64_t)frames - pregap_in_file;
		track->chd_logical_data_end =
			track->chd_logical_end - (uint64_t)padframes;
		track->chd_frames = (uint32_t)frames;
		track->chd_pregap = (uint32_t)pregap;
		track->chd_postgap = (uint32_t)postgap;
		track->chd_pregap_stored = (pregap_in_file != 0);
		track->chd_subtype_type = subcode_type;
		track->chd_pgsub_type = pgsub_type;

		if (subcode_type != CD_SUB_NONE ||
		    pgsub_type != CD_SUB_NONE)
			subChanMixed = TRUE;

		strncpy(track->chd_subtype, subtype,
			sizeof(track->chd_subtype) - 1);
		strncpy(track->chd_pgtype, pgtype,
			sizeof(track->chd_pgtype) - 1);
		strncpy(track->chd_pgsub, pgsub,
			sizeof(track->chd_pgsub) - 1);

		if (track->chd_logical_start > UINT32_MAX - 150 ||
		    track->chd_logical_data_end < track->chd_logical_start ||
		    track->chd_logical_data_end - track->chd_logical_start >
			UINT32_MAX)
			return -1;

		sec2msf((unsigned int)(track->chd_logical_start + 150),
			(char *)track->start);
		sec2msf((unsigned int)(track->chd_logical_data_end -
			track->chd_logical_start), (char *)track->length);

		physical_offset += padded_frames;
		logical_cursor = track->chd_logical_end + (uint64_t)postgap;
		if (logical_cursor < track->chd_logical_end)
			return -1;

		numtracks++;
	}

	{
		char extra_metadata[256];
		uint32_t resultlen = 0;
		uint32_t resulttag = 0;
		uint8_t resultflags = 0;
		chd_error err;

		unsigned int tag_index;

		for (tag_index = 0;
		     tag_index < sizeof(metadata_tags) / sizeof(metadata_tags[0]);
		     tag_index++) {
			err = chd_get_metadata(chdHandle,
				metadata_tags[tag_index], MAXTRACKS - 1,
				extra_metadata, sizeof(extra_metadata) - 1,
				&resultlen, &resulttag, &resultflags);

			if (err == CHDERR_NONE)
				return -1;
			if (err != CHDERR_METADATA_NOT_FOUND)
				return -1;
		}
	}

	if (numtracks == 0 || logical_cursor > UINT32_MAX - 150)
		return -1;

	chdLeadout = logical_cursor;
	cddaBigEndian = (selected_metadata_tag != GDROM_OLD_METADATA_TAG);

	return 0;
}

/* Open and validate a native CHD CD image. */
static int chd_open_image(void)
{
	chd_error err;

	if (cdHandle == NULL || chdHandle != NULL)
		return -1;

	err = chd_open_file(cdHandle, CHD_OPEN_READ, NULL, &chdHandle);
	if (err != CHDERR_NONE)
		goto fail;

	chdHeader = chd_get_header(chdHandle);
	if (chdHeader == NULL ||
	    chdHeader->unitbytes != CD_FRAME_SIZE ||
	    chdHeader->hunkbytes == 0 ||
	    chdHeader->hunkbytes % CD_FRAME_SIZE != 0 ||
	    chdHeader->logicalbytes % CD_FRAME_SIZE != 0)
		goto fail;

	chdHunkBuffer = malloc(chdHeader->hunkbytes);
	if (chdHunkBuffer == NULL)
		goto fail;

	chdCachedHunk = UINT32_MAX;

	if (chd_parse_metadata() != 0)
		goto fail;

	chdActive = TRUE;
	return 0;

fail:
	free(chdHunkBuffer);
	chdHunkBuffer = NULL;

	if (chdHandle != NULL)
		chd_close(chdHandle);

	chdHandle = NULL;
	chdHeader = NULL;
	chdCachedHunk = UINT32_MAX;
	chdActive = FALSE;
	chdLeadout = 0;
	clear_track_table();
	return -1;
}

// Parse a strict MM:SS:FF value into MSF bytes.
static int tok2msf(const char *time, char *msf)
{
	unsigned int values[3] = { 0, 0, 0 };
	const char *p = time;
	int field;

	if (time == NULL || msf == NULL)
		return 0;

	for (field = 0; field < 3; field++) {
		unsigned int digits = 0;

		while (*p >= '0' && *p <= '9') {
			if (++digits > 2)
				return 0;

			values[field] = values[field] * 10 + (unsigned int)(*p - '0');
			p++;
		}

		if (digits == 0)
			return 0;

		if (field < 2) {
			if (*p != ':')
				return 0;
			p++;
		}
	}

	if (*p != '\0' || values[0] > 99 ||
	    values[1] > 59 || values[2] > 74)
		return 0;

	msf[0] = (char)values[0];
	msf[1] = (char)values[1];
	msf[2] = (char)values[2];

	return 1;
}

static int get_cdda_type(const char *str)
{
	size_t lenstr;

	if (str == NULL)
		return BIN;

	lenstr = strlen(str);
	if (lenstr < 3)
		return BIN;

	if (strcmp(str + lenstr - 3, "bin") == 0) {
		return BIN;
	}
#ifdef ENABLE_CCDDA1
	else if (strcmp(str + lenstr - 3, "mp3") == 0) {
		return MP3;
	}
	else if (strcmp(str + lenstr - 3, "ape") == 0) {
		return APE;
	}
	else if (lenstr >= 4 &&
	         strcmp(str + lenstr - 4, "flac") == 0) {
		return FLAC;
	}
#endif
#ifdef ENABLE_CCDDA
	else {
		return CCDDA;
	}
#else
	else {
		static boolean ccddaWarn = TRUE;
		if (ccddaWarn) {
			SysMessage(_(" -> Compressed CDDA support is not compiled with this version. Such tracks will be silent."));
			ccddaWarn = FALSE;
		}
	}
#endif
	return BIN; // no valid extension or no support; assume bin
}

static int get_compressed_cdda_track_length(const char* filepath) {
	int seconds = -1;
#ifdef ENABLE_CCDDA
	av_register_all();

	AVFormatContext * inAudioFormat = NULL;
	inAudioFormat = avformat_alloc_context();
	int errorCode = avformat_open_input(&inAudioFormat, filepath, NULL, NULL);
	avformat_find_stream_info(inAudioFormat, NULL);
	seconds = (int)(inAudioFormat->duration/AV_TIME_BASE);
	avformat_close_input(&inAudioFormat);
#endif
	return seconds;
}


#ifdef ENABLE_CCDDA
static int decode_compressed_cdda_track(FILE* outfile, const char* infilepath, s32 id) {
	AVCodec *codec;
	AVCodecContext *c=NULL;
	AVFormatContext *inAudioFormat = NULL;
	s32 len;
	AVPacket avpkt;
	AVFrame *decoded_frame = NULL;
	s32 got_frame = 0, moreFrames = 1;
	s32 audio_stream_index;
	s32 ret;

	//av_init_packet(&avpkt);

	avcodec_register_all();

	inAudioFormat = avformat_alloc_context();
	int errorCode = avformat_open_input(&inAudioFormat, infilepath, NULL, NULL);
	if (errorCode) {
		SysMessage(_("Audio file opening failed!\n"));
		return errorCode;
	}
	avformat_find_stream_info(inAudioFormat, NULL);

	/* select the audio stream */
	ret = av_find_best_stream(inAudioFormat, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
	if (ret < 0) {
		avformat_close_input(&inAudioFormat);
		SysMessage(_("Couldn't find any audio stream in file\n"));
		return ret;
	}
	audio_stream_index = ret;
	c = inAudioFormat->streams[audio_stream_index]->codec;
	av_opt_set_int(c, "refcounted_frames", 1, 0);

	c->sample_fmt = AV_SAMPLE_FMT_S16;
	c->channels = 2;
	c->sample_rate = 44100;

	/* open it */
	if (avcodec_open2(c, codec, NULL) < 0) {
		SysMessage(_("Audio decoder opening failed. Compressed audio support not available.\n"));
		avformat_close_input(&inAudioFormat);
		return 3; // codec open failed
	}
	//http://ffmpeg.org/doxygen/trunk/doc_2examples_2filtering_audio_8c-example.html#a80
	//http://blog.tomaka17.com/2012/03/libavcodeclibavformat-tutorial/
	do {
		if ((moreFrames=av_read_frame(inAudioFormat, &avpkt)) < 0) {// returns non-zero on error
			break;
		}

		if (avpkt.stream_index != audio_stream_index) {
			continue;
		}

		if (!decoded_frame) {
			if (!(decoded_frame = avcodec_alloc_frame())) {
				SysMessage(_(" -> Error allocating audio frame buffer. This track will not be available."));
				avformat_close_input(&inAudioFormat);
				av_free(&decoded_frame);
				return 1; // error decoding frame
			}
		} else {
			avcodec_get_frame_defaults(decoded_frame);
		}
		len = avcodec_decode_audio4(c, decoded_frame, &got_frame, &avpkt);
		if (len > 0 && got_frame) {
			/* if a frame has been decoded, output it */
			int data_size = av_samples_get_buffer_size(NULL, c->channels,
								decoded_frame->nb_samples,
								c->sample_fmt, 1);
			//printf ("Channels %i/%i: %i -> %i/%i\n", len, data_size, decoded_frame->sample_rate, c->channels, c->sample_rate);
			fwrite(decoded_frame->data[0], 1, data_size, outfile);
		}
		av_free_packet(&avpkt);
		//avcodec_free_frame(&decoded_frame);
	} while (moreFrames >= 0); // TODO: check for possible leaks

	// file will be closed later on, now just flush it
	fflush(outfile);

	avformat_close_input(&inAudioFormat);

	// TODO not sure if all resources are freed...
	//avcodec_close(c);
	//av_free(c);
	//av_free(&decoded_frame);
	return 0;
}
#endif

static int do_decode_cdda(struct trackinfo* tri, u32 tracknumber) {
#ifndef ENABLE_CCDDA
	return 4;
#else
	FILE *decoded_cdda;
	FILE *decoded_handle;
	void *decoded_buffer;
	long decoded_size;
	size_t bytes_read;
	int ret;

	decoded_cdda = tmpfile();
	if (decoded_cdda == NULL) {
		SysMessage(_("Could not create temporary file to decode CDDA TRACK: %s\n"), tri->filepath);
		return -1;
	}

	SysPrintf(_("Decoding audio tr#%u (%s)..."), tracknumber, tri->filepath);
	ret = decode_compressed_cdda_track(decoded_cdda, tri->filepath, tri->cddatype);
	if (ret != 0)
		goto decode_fail;

	if (fflush(decoded_cdda) != 0 || fseek(decoded_cdda, 0, SEEK_END) != 0)
		goto decode_fail;

	decoded_size = ftell(decoded_cdda);
	if (decoded_size <= 0 ||
	    (unsigned long)decoded_size > UINT_MAX ||
	    decoded_size % CD_FRAMESIZE_RAW != 0) {
		SysMessage(_("Invalid decoded CDDA length: %s\n"), tri->filepath);
		goto decode_fail;
	}

	if (fseek(decoded_cdda, 0, SEEK_SET) != 0)
		goto decode_fail;

	decoded_buffer = malloc((size_t)decoded_size);
	if (decoded_buffer == NULL) {
		SysMessage(_("Could not allocate memory to decode CDDA TRACK: %s\n"), tri->filepath);
		goto decode_fail;
	}

	bytes_read = fread(decoded_buffer, 1, (size_t)decoded_size, decoded_cdda);
	if (bytes_read != (size_t)decoded_size) {
		free(decoded_buffer);
		goto decode_fail;
	}

	decoded_handle = fmemopen(decoded_buffer, (size_t)decoded_size, "rb");
	if (decoded_handle == NULL) {
		free(decoded_buffer);
		goto decode_fail;
	}

	if (tri->handle != NULL)
		fclose(tri->handle);

	tri->handle = decoded_handle;
	tri->decoded_buffer = decoded_buffer;
	tri->len_decoded_buffer = (u32)decoded_size;
	tri->cddatype = BIN;

	fclose(decoded_cdda);
	SysPrintf(_("OK\n"));
	return 0;

decode_fail:
	fclose(decoded_cdda);
	return ret != 0 ? ret : -1;
#endif
}

// this function tries to get the .toc file of the given .bin
// the necessary data is put into the ti (trackinformation)-array
static int parsetoc(const char *isofile) {
	char			tocname[MAXPATHLEN];
	FILE			*fi;
	char			linebuf[256], tmp[256], name[256];
	char			*token;
	char			time[20], time2[20];
	unsigned int	t, sector_offs, sector_size;
	unsigned int	current_zero_gap = 0;
	int			source_seen = 0;


	// copy name of the iso and change extension from .bin to .toc
	strncpy(tocname, isofile, sizeof(tocname));
	tocname[MAXPATHLEN - 1] = '\0';
	if (strlen(tocname) >= 4) {
		strcpy(tocname + strlen(tocname) - 4, ".toc");
	}
	else {
		return -1;
	}

	if ((fi = fopen(tocname, "r")) == NULL) {
		// try changing extension to .cue (to satisfy some stupid tutorials)
		strcpy(tocname + strlen(tocname) - 4, ".cue");
		if ((fi = fopen(tocname, "r")) == NULL) {
			// if filename is image.toc.bin, try removing .bin (for Brasero)
			strcpy(tocname, isofile);
			t = strlen(tocname);
			if (t >= 8 && strcmp(tocname + t - 8, ".toc.bin") == 0) {
				tocname[t - 4] = '\0';
				if ((fi = fopen(tocname, "r")) == NULL) {
					return -1;
				}
			}
			else {
				return -1;
			}
		}
	}

	const int saved_cddaBigEndian = cddaBigEndian;
	const int saved_subChanMixed = subChanMixed;
	const int saved_subChanRaw = subChanRaw;
	const unsigned int saved_pregapOffset = pregapOffset;

	clear_track_table();
	cddaBigEndian = TRUE; // cdrdao uses big-endian for CD Audio

	sector_size = CD_FRAMESIZE_RAW;
	sector_offs = 2 * 75;

	// parse the .toc file
	while (fgets(linebuf, sizeof(linebuf), fi) != NULL) {
		// search for tracks
		strncpy(tmp, linebuf, sizeof(linebuf));
		token = strtok(tmp, " \t\r\n");

		if (token == NULL) continue;

		if (!strcmp(token, "TRACK")) {
			if (numtracks > 0 && !source_seen) {
				SysPrintf(".toc: previous track has no source\n");
				goto toc_fail;
			}
			// get and validate type of track before changing parser state
			token = strtok(NULL, " \t\r\n");
			if (token == NULL ||
				(strcmp(token, "MODE2_RAW") != 0 &&
				 strcmp(token, "AUDIO") != 0)) {
				goto toc_fail;
			}

			if (numtracks >= MAXTRACKS - 1) {
				goto toc_fail;
			}

			if (current_zero_gap > UINT_MAX - sector_offs) {
				SysPrintf(".toc: sector offset overflow\n");
				goto toc_fail;
			}
			sector_offs += current_zero_gap;
			current_zero_gap = 0;
			numtracks++;
			source_seen = 0;

			if (strcmp(token, "MODE2_RAW") == 0) {
				ti[numtracks].type = DATA;
				sec2msf(2 * 75, ti[numtracks].start); // assume data track on 0:2:0

				// check if this image contains mixed subchannel data
				token = strtok(NULL, " \t\r\n");
				if (token != NULL) {
					if (strcmp(token, "RW") != 0 &&
					    strcmp(token, "RW_RAW") != 0) {
						SysPrintf(".toc: invalid subchannel type\n");
						goto toc_fail;
					}
					sector_size = CD_FRAMESIZE_RAW + SUB_FRAMESIZE;
					subChanMixed = TRUE;
					if (strcmp(token, "RW_RAW") == 0)
						subChanRaw = TRUE;
				}
			}
			else {
				ti[numtracks].type = CDDA;
			}
		}
		else if (!strcmp(token, "DATAFILE")) {
			if (source_seen) {
				SysPrintf(".toc: duplicate track source\n");
				goto toc_fail;
			}
			if (numtracks < 1 ||
				(ti[numtracks].type != CDDA && ti[numtracks].type != DATA)) {
				SysPrintf(".toc: invalid DATAFILE track\n");
				goto toc_fail;
			}

			if (ti[numtracks].type == CDDA) {
				unsigned int file_offset = 0;
				unsigned int digit;
				char offset_text[20];
				const char *offset_ptr;

				if (sector_size == 0 ||
					sscanf(linebuf, "DATAFILE \"%255[^\"]\" #%19s %19s",
						name, offset_text, time2) != 3 ||
					!tok2msf(time2, (char *)ti[numtracks].length)) {
					SysPrintf(".toc: invalid DATAFILE\n");
					goto toc_fail;
				}

				/* Accept only an unsigned decimal byte offset. */
				offset_ptr = offset_text;
				while (*offset_ptr >= '0' && *offset_ptr <= '9') {
					digit = (unsigned int)(*offset_ptr - '0');
					if (file_offset > (UINT_MAX - digit) / 10) {
						SysPrintf(".toc: DATAFILE offset overflow\n");
						goto toc_fail;
					}
					file_offset = file_offset * 10 + digit;
					offset_ptr++;
				}
				if (offset_ptr == offset_text || *offset_ptr != '\0') {
					SysPrintf(".toc: invalid DATAFILE offset\n");
					goto toc_fail;
				}

				if (file_offset / sector_size > UINT_MAX - sector_offs) {
					SysPrintf(".toc: DATAFILE sector overflow\n");
					goto toc_fail;
				}

				ti[numtracks].start_offset = file_offset;
				t = file_offset / sector_size + sector_offs;
				sec2msf(t, (char *)&ti[numtracks].start);
			}
			else {
				if (sscanf(linebuf, "DATAFILE \"%255[^\"]\" %19s",
						name, time) != 2 ||
					!tok2msf(time, (char *)ti[numtracks].length)) {
					SysPrintf(".toc: invalid DATAFILE\n");
					goto toc_fail;
				}
			}
			if (msf2sec(ti[numtracks].length) == 0) {
				SysPrintf(".toc: zero DATAFILE duration\n");
				goto toc_fail;
			}
			source_seen = 1;
		}
		else if (!strcmp(token, "FILE")) {
			if (source_seen) {
				SysPrintf(".toc: duplicate track source\n");
				goto toc_fail;
			}
			unsigned int file_offset = 0;
			unsigned int digit;
			char offset_text[20];
			const char *offset_ptr;
			unsigned int relative_start;
			unsigned int absolute_start;
			char start_msf[3], length_msf[3];

			if (numtracks < 1 || sector_size == 0 ||
				sscanf(linebuf, "FILE \"%255[^\"]\" #%19s %19s %19s",
					name, offset_text, time, time2) != 4 ||
				!tok2msf(time, start_msf) ||
				!tok2msf(time2, length_msf)) {
				SysPrintf(".toc: invalid FILE\n");
				goto toc_fail;
			}

			/* Accept only an unsigned decimal byte offset. */
			offset_ptr = offset_text;
			while (*offset_ptr >= '0' && *offset_ptr <= '9') {
				digit = (unsigned int)(*offset_ptr - '0');
				if (file_offset > (UINT_MAX - digit) / 10) {
					SysPrintf(".toc: FILE offset overflow\n");
					goto toc_fail;
				}
				file_offset = file_offset * 10 + digit;
				offset_ptr++;
			}
			if (offset_ptr == offset_text || *offset_ptr != '\0') {
				SysPrintf(".toc: invalid FILE offset\n");
				goto toc_fail;
			}

			relative_start = msf2sec(start_msf);
			if (relative_start >
					(UINT_MAX - file_offset) / sector_size) {
				SysPrintf(".toc: FILE offset overflow\n");
				goto toc_fail;
			}

			absolute_start = file_offset + relative_start * sector_size;
			if (absolute_start / sector_size >
					UINT_MAX - sector_offs) {
				SysPrintf(".toc: FILE sector overflow\n");
				goto toc_fail;
			}

			ti[numtracks].start_offset = absolute_start;
			t = absolute_start / sector_size + sector_offs;
			sec2msf(t, (char *)&ti[numtracks].start);
			memcpy(ti[numtracks].length, length_msf, sizeof(length_msf));
			if (msf2sec(ti[numtracks].length) == 0) {
				SysPrintf(".toc: zero FILE duration\n");
				goto toc_fail;
			}
			source_seen = 1;
		}
		else if (!strcmp(token, "ZERO") || !strcmp(token, "SILENCE")) {
			// skip unneeded optional fields
			while ((token = strtok(NULL, " \t\r\n")) != NULL) {
				if (strchr(token, ':') != NULL)
					break;
			}
			if (token != NULL) {
				if (!tok2msf(token, tmp)) {
					SysPrintf(".toc: invalid ZERO/SILENCE time\n");
					goto toc_fail;
				}
				current_zero_gap = msf2sec(tmp);
			}
			if (numtracks > 1) {
				uint64_t pregap_position;

				if (sector_size == 0) {
					SysPrintf(".toc: invalid sector size\n");
					goto toc_fail;
				}

				t = ti[numtracks - 1].start_offset / sector_size;
				pregap_position = (uint64_t)t +
					msf2sec(ti[numtracks - 1].length);

				if (pregap_position > UINT_MAX) {
					SysPrintf(".toc: pregap offset overflow\n");
					goto toc_fail;
				}

				pregapOffset = (unsigned int)pregap_position;
			}
		}
		else if (!strcmp(token, "START")) {
			token = strtok(NULL, " \t\r\n");
			if (numtracks < 1 || token == NULL || !tok2msf(token, tmp)) {
				SysPrintf(".toc: invalid START time\n");
				goto toc_fail;
			}

			t = msf2sec(tmp);
			if (t < current_zero_gap || sector_size == 0) {
				SysPrintf(".toc: invalid START offset\n");
				goto toc_fail;
			}

			{
				uint64_t byte_offset;
				uint64_t logical_start;

				byte_offset = (uint64_t)ti[numtracks].start_offset +
					(uint64_t)(t - current_zero_gap) * sector_size;

				logical_start = (uint64_t)msf2sec(ti[numtracks].start) + t;

				if (byte_offset > UINT32_MAX ||
					logical_start > UINT_MAX ||
					logical_start / (75 * 60) > UCHAR_MAX) {
					SysPrintf(".toc: START offset overflow\n");
					goto toc_fail;
				}

				ti[numtracks].start_offset = (u32)byte_offset;
				sec2msf((unsigned int)logical_start,
					(char *)&ti[numtracks].start);
			}
		}
	}

	if (ferror(fi)) {
		SysPrintf(".toc: read error\n");
		goto toc_fail;
	}

	if (numtracks < 1 || !source_seen)
		goto toc_fail;

	fclose(fi);
	return 0;

toc_fail:
	fclose(fi);
	clear_track_table();
	cddaBigEndian = saved_cddaBigEndian;
	subChanMixed = saved_subChanMixed;
	subChanRaw = saved_subChanRaw;
	pregapOffset = saved_pregapOffset;
	return -1;
}

// this function tries to get the .cue file of the given .bin
// the necessary data is put into the ti (trackinformation)-array
static int parsecue(const char *isofile) {
	char			cuename[MAXPATHLEN];
	char			filepath[MAXPATHLEN];
	char			cue_dir[MAXPATHLEN];
	FILE			*fi;
	char			*token;
	char			time[20];
	char			*tmp;
	char			linebuf[256], tmpb[256], dummy[256];
	unsigned int	t, file_len, mode, sector_offs;
	unsigned int	cue_file_index = 0;
	unsigned int	cue_file_base_lba = 0;
	FILE *active_file_handle = NULL;
	ECMContext *active_ecm_context = NULL;
	unsigned int	sector_size = 2352;
	unsigned int	cue_file_sector_size = 0;
	long cue_file_size = 0;
	boolean file_seen = FALSE;
	boolean file_has_track = FALSE;
	boolean index00_seen = FALSE;
	boolean pregap_seen = FALSE;


	// copy name of the iso and change extension from .bin to .cue
	strncpy(cuename, isofile, sizeof(cuename));
	cuename[MAXPATHLEN - 1] = '\0';
	if (strlen(cuename) >= 4) {
		strcpy(cuename + strlen(cuename) - 4, ".cue");
	}
	else {
		return -1;
	}

	if ((fi = fopen(cuename, "r")) == NULL) {
		return -1;
	}

	// Some stupid tutorials wrongly tell users to use cdrdao to rip a
	// "bin/cue" image, which is in fact a "bin/toc" image. So let's check
	// that...
	if (fgets(linebuf, sizeof(linebuf), fi) != NULL) {
		if (!strncmp(linebuf, "CD_ROM_XA", 9)) {
			// Don't proceed further, as this is actually a .toc file rather
			// than a .cue file.
			fclose(fi);
			return parsetoc(isofile);
		}
		fseek(fi, 0, SEEK_SET);
	}

	// build the directory path for files referenced in .cue
	strncpy(cue_dir, cuename, sizeof(cue_dir));
	cue_dir[sizeof(cue_dir) - 1] = 0;
	tmp = strrchr(cue_dir, '/');
	if (tmp == NULL)
		tmp = strrchr(cue_dir, '\\');
	if (tmp != NULL)
		*(tmp + 1) = 0;
	else
		cue_dir[0] = 0;

	clear_track_table();

	file_len = 0;
	sector_offs = 2 * 75;

	while (fgets(linebuf, sizeof(linebuf), fi) != NULL) {
		size_t line_len = strlen(linebuf);

		if (line_len > 0 && linebuf[line_len - 1] != '\n') {
			int next_char = fgetc(fi);

			if (next_char != EOF && next_char != '\n') {
				SysPrintf(".cue: line exceeds parser buffer size\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			if (ferror(fi)) {
				SysPrintf(".cue: read error\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
		}

		strncpy(dummy, linebuf, sizeof(linebuf));
		token = strtok(dummy, " ");

		if (token == NULL) {
			continue;
		}

		if (!strcmp(token, "TRACK")) {
			if (!file_seen) {
				SysPrintf(".cue: TRACK without FILE\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			{
				unsigned int cue_track_number;
				unsigned int cue_mode = 0, cue_sector_size = 0;
				char cue_track_type[16], cue_extra;
				int fields;

				fields = sscanf(linebuf, " TRACK %u %15s %c",
				                &cue_track_number, cue_track_type, &cue_extra);
				if (fields != 2 ||
				    (strcmp(cue_track_type, "AUDIO") != 0 &&
				     (sscanf(cue_track_type, "MODE%u/%u%c",
				             &cue_mode, &cue_sector_size, &cue_extra) != 2 ||
				      cue_sector_size == 0))) {
					SysPrintf(".cue: invalid TRACK declaration\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}
				if (cue_track_number != (unsigned int)numtracks + 1) {
					SysPrintf(".cue: invalid TRACK number\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}
				(void)cue_mode;
			}
			file_has_track = TRUE;
			index00_seen = FALSE;
			pregap_seen = FALSE;

			if (numtracks >= MAXTRACKS - 1) {
				fclose(fi);
				clear_track_table();
				return -1;
			}
			numtracks++;

			sector_size = 0;
			if (strstr(linebuf, "AUDIO") != NULL) {
				s32 accurate_len = 0;
				ti[numtracks].type = CDDA;
				sector_size = CD_FRAMESIZE_RAW;
				file_len = (unsigned int)(cue_file_size / CD_FRAMESIZE_RAW);

				/* ECM may contain AUDIO sectors as raw META payload. */
				if (active_ecm_context == NULL && is_ecm_filename(filepath)) {
					ECMContext *new_context;

					if (active_file_handle == NULL ||
					    (new_context = calloc(1, sizeof(*new_context))) == NULL) {
						SysPrintf(".cue: failed to allocate ECM context\n");
						fclose(fi);
						clear_track_table();
						return -1;
					}

					if (handleecm_ctx(filepath, active_file_handle,
							 new_context, &accurate_len) != 0) {
						SysPrintf(".cue: invalid or unreadable ECM file\n");
						free(new_context);
						fclose(fi);
						clear_track_table();
						return -1;
					}

					active_ecm_context = new_context;
				}

				if (active_ecm_context != NULL) {
					ti[numtracks].ecm = active_ecm_context;
					active_ecm_context->refcount++;
					if (active_ecm_context->sector_count > 0)
						file_len = active_ecm_context->sector_count;
					else if (accurate_len > 0)
						file_len = (unsigned int)accurate_len;
				}

				// Check if extension is mp3, etc, for compressed audio formats
				if (ti[numtracks].handle != NULL &&
				    (ti[numtracks].cddatype = get_cdda_type(filepath)) > BIN) {
					int path_len = snprintf(ti[numtracks].filepath,
						sizeof(ti[numtracks].filepath), "%s", filepath);

					if (path_len < 0 ||
					    (size_t)path_len >= sizeof(ti[numtracks].filepath) ||
					    do_decode_cdda(&(ti[numtracks]), numtracks) != 0) {
						SysPrintf(".cue: failed to decode compressed AUDIO track\n");
						fclose(fi);
						clear_track_table();
						return -1;
					}

					file_len = ti[numtracks].len_decoded_buffer / CD_FRAMESIZE_RAW;
				}
			}
			else if (sscanf(linebuf, " TRACK %u MODE%u/%u", &t, &mode, &sector_size) == 3) {
				s32 accurate_len = 0;
				int archive_ret;

				if (sector_size == 0 ||
				    (unsigned long)(cue_file_size / sector_size) > UINT_MAX) {
					SysPrintf(".cue: invalid DATA file length\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				file_len = (unsigned int)(cue_file_size / sector_size);
				ti[numtracks].type = DATA;
				/*
				 * Detect ECM once per physical FILE. All tracks belonging
				 * to this CUE FILE share the same decoding context.
				 */
				if (active_ecm_context == NULL && is_ecm_filename(filepath)) {
					ECMContext *new_context;

					if (active_file_handle == NULL ||
					    (new_context = calloc(1, sizeof(*new_context))) == NULL) {
						SysPrintf(".cue: failed to allocate ECM context\n");
						fclose(fi);
						clear_track_table();
						return -1;
					}

					if (handleecm_ctx(filepath, active_file_handle,
							 new_context, &accurate_len) != 0) {
						SysPrintf(".cue: invalid or unreadable ECM file\n");
						free(new_context);
						fclose(fi);
						clear_track_table();
						return -1;
					}

					active_ecm_context = new_context;
				}

				if (active_ecm_context != NULL) {
					ti[numtracks].ecm = active_ecm_context;
					active_ecm_context->refcount++;

					/* Reuse the decoded physical FILE length on every track. */
					if (active_ecm_context->sector_count > 0)
						file_len = active_ecm_context->sector_count;
					else if (accurate_len > 0)
						file_len = (unsigned int)accurate_len;
				}
				else if ((archive_ret = handlearchive(filepath, &accurate_len)) == -2) {
					SysPrintf(".cue: archive extraction failed\n");
					fclose(fi);
					clear_track_table();
					return -2;
				}
				else if (archive_ret == 0) {
					if (accurate_len > 0) {
						/* ECM contained inside the archive. */
						file_len = (unsigned int)accurate_len;
					}
					else if (archive_entry_size_bytes == 0 ||
						 archive_entry_size_bytes % sector_size != 0 ||
						 archive_entry_size_bytes / sector_size > UINT_MAX) {
						SysPrintf(".cue: archive entry has invalid logical length\n");
						fclose(fi);
						clear_track_table();
						return -2;
					}
					else {
						file_len = (unsigned int)(
							archive_entry_size_bytes / sector_size);
					}
				}
			} else {
				SysPrintf(".cue: failed to parse TRACK\n");
				ti[numtracks].type = numtracks == 1 ? DATA : CDDA;
			}
			if (sector_size == 0) // TODO isMode1ISO?
				sector_size = CD_FRAMESIZE_RAW;

			/* A FILE uses one physical sector size for all its tracks. */
			if (cue_file_sector_size == 0)
				cue_file_sector_size = sector_size;
			else if (cue_file_sector_size != sector_size) {
				SysPrintf(".cue: mixed sector sizes within one FILE are not supported\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			ti[numtracks].cue_file_index = cue_file_index;
			ti[numtracks].cue_file_base_lba = cue_file_base_lba;
			ti[numtracks].cue_sector_size = sector_size;
		}
		else if (!strcmp(token, "INDEX")) {
			unsigned int index_number;
			unsigned int index_sector;
			unsigned int absolute_sector;

			if (numtracks == 0) {
				SysPrintf(".cue: INDEX without TRACK\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			if (sscanf(linebuf, " INDEX %2u %19s",
			           &index_number, time) != 2 ||
			    !tok2msf(time, dummy)) {
				SysPrintf(".cue: invalid INDEX time\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			index_sector = msf2sec(dummy);

			if (index_sector > UINT_MAX - sector_offs ||
			    index_sector >= 256U * 60U * 75U - sector_offs) {
				SysPrintf(".cue: INDEX sector overflow\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			absolute_sector = index_sector + sector_offs;

			/*
			 * INDEX 00 marks the beginning of the stored pregap.
			 * It defines the end of the preceding track, but not
			 * the logical start of the current track.
			 */
			if (index_number == 0) {
				if (index00_seen) {
					SysPrintf(".cue: duplicate INDEX 00\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				if (index_sector > file_len) {
					SysPrintf(".cue: INDEX 00 beyond end of FILE\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				if (ti[numtracks].cue_index01_valid &&
				    index_sector >
				    ti[numtracks].cue_index01_offset / sector_size) {
					SysPrintf(".cue: INDEX 00 follows INDEX 01\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				if (index_sector > UINT32_MAX / sector_size) {
					SysPrintf(".cue: INDEX 00 offset overflow\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				ti[numtracks].cue_index00_offset =
					index_sector * sector_size;
				ti[numtracks].cue_index00_lba =
					absolute_sector - 2 * 75;
				ti[numtracks].cue_index00_valid = TRUE;
				index00_seen = TRUE;

				if (numtracks > 1 &&
				    ti[numtracks].handle == NULL) {
					unsigned int previous_start =
						msf2sec(ti[numtracks - 1].start);

					if (absolute_sector < previous_start ||
					    absolute_sector - previous_start >=
					    256U * 60U * 75U) {
						SysPrintf(".cue: invalid INDEX 00 position\n");
						fclose(fi);
						clear_track_table();
						return -1;
					}

					sec2msf(absolute_sector - previous_start,
					        ti[numtracks - 1].length);
				}
				continue;
			}

			/* INDEX 01 defines the current track's logical start. */
			if (index_number != 1)
				continue;

			if (index00_seen &&
			    index_sector <
			    ti[numtracks].cue_index00_offset / sector_size) {
				SysPrintf(".cue: INDEX 01 precedes INDEX 00\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			if (index_sector > UINT32_MAX / sector_size) {
				SysPrintf(".cue: INDEX offset overflow\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			ti[numtracks].start_offset = index_sector * sector_size;
			ti[numtracks].cue_index01_offset =
				index_sector * sector_size;
			ti[numtracks].cue_index01_lba =
				absolute_sector - 2 * 75;
			ti[numtracks].cue_index01_valid = TRUE;
			sec2msf(absolute_sector, ti[numtracks].start);

			if (index_sector > file_len) {
				SysPrintf(".cue: INDEX beyond end of FILE\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			t = file_len - index_sector;
			if (t >= 256U * 60U * 75U) {
				SysPrintf(".cue: track length exceeds MSF range\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			sec2msf(t, ti[numtracks].length);

			if (numtracks > 1 &&
			    ti[numtracks].handle == NULL &&
			    !index00_seen) {
				unsigned int previous_start =
					msf2sec(ti[numtracks - 1].start);

				if (absolute_sector < previous_start ||
				    absolute_sector - previous_start >=
				    256U * 60U * 75U) {
					SysPrintf(".cue: INDEX before previous track\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				sec2msf(absolute_sector - previous_start,
				        ti[numtracks - 1].length);
			}

			if (numtracks > 1 && pregapOffset == -1) {
				if (absolute_sector < 2 * 75 ||
				    absolute_sector - 2 * 75 > UINT_MAX) {
					SysPrintf(".cue: invalid pregap offset\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}
				pregapOffset = (unsigned int)(absolute_sector - 2 * 75);
			}
		}
		else if (!strcmp(token, "PREGAP")) {
			if (numtracks == 0) {
				SysPrintf(".cue: PREGAP without TRACK\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			if (pregap_seen || ti[numtracks].cue_index01_valid) {
				SysPrintf(".cue: duplicate or misplaced PREGAP\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			if (sscanf(linebuf, " PREGAP %19s", time) != 1 ||
			    !tok2msf(time, dummy)) {
				SysPrintf(".cue: invalid PREGAP time\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			{
				unsigned int gap = msf2sec(dummy);

				if (gap > UINT_MAX - sector_offs) {
					SysPrintf(".cue: PREGAP sector overflow\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				sector_offs += gap;
			}
			pregap_seen = TRUE;
			pregapOffset = -1; // mark to fill track start_offset
		}
		else if (!strcmp(token, "FILE")) {
			if (file_seen && !file_has_track) {
				SysPrintf(".cue: FILE without preceding TRACK\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			if (numtracks >= MAXTRACKS - 1) {
				fclose(fi);
				clear_track_table();
				return -1;
			}
			tmpb[0] = 0;
			t = sscanf(linebuf, " FILE \"%255[^\"]\"", tmpb);
			if (t != 1)
				t = sscanf(linebuf, " FILE %255s", tmpb);

			if (t != 1 || tmpb[0] == 0) {
				SysPrintf(".cue: invalid FILE directive\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			/* First try the path exactly as written in the CUE. */
			ti[numtracks + 1].handle = fopen(tmpb, "rb");
			if (ti[numtracks + 1].handle != NULL) {
				if (snprintf(filepath, sizeof(filepath), "%s", tmpb) >=
				    (int)sizeof(filepath)) {
					fclose(fi);
					clear_track_table();
					return -1;
				}
			}
			else {
				/* Resolve relative paths against the CUE directory. */
				if (tmpb[0] == '/') {
					if (snprintf(filepath, sizeof(filepath), "%s", tmpb) >=
					    (int)sizeof(filepath)) {
						fclose(fi);
						clear_track_table();
						return -1;
					}
				}
				else if (snprintf(filepath, sizeof(filepath), "%s%s",
						  cue_dir, tmpb) >= (int)sizeof(filepath)) {
					SysPrintf(".cue: FILE path is too long\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				ti[numtracks + 1].handle = fopen(filepath, "rb");
			}

			// update global offset if this is not first file in this .cue
			if (numtracks + 1 > 1) {
				if (file_len > UINT_MAX - sector_offs) {
					SysPrintf(".cue: FILE sector overflow\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				multifile = TRUE;
				sector_offs += file_len;
			}

			if (cue_file_index == UINT_MAX) {
				SysPrintf(".cue: too many FILE entries\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			cue_file_index++;
			cue_file_base_lba = sector_offs - 2 * 75;
			active_file_handle = ti[numtracks + 1].handle;
			active_ecm_context = NULL;

			file_seen = TRUE;
			file_has_track = FALSE;
			file_len = 0;
			cue_file_sector_size = 0;
			if (ti[numtracks + 1].handle == NULL) {
				SysMessage(_("\ncould not open: %s\n"), filepath);
				fclose(fi);
				clear_track_table();
				return -1;
			}

			// File length, compressed audio length will be calculated in AUDIO tag
			{
				if (fseek(ti[numtracks + 1].handle, 0, SEEK_END) != 0 ||
				    (cue_file_size = ftell(ti[numtracks + 1].handle)) < 0 ||
				    (unsigned long)(cue_file_size / CD_FRAMESIZE_RAW) > UINT_MAX) {
					SysPrintf(".cue: could not determine FILE size\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				file_len = (unsigned int)(cue_file_size / CD_FRAMESIZE_RAW);
			}

			if (numtracks == 0 && strlen(isofile) >= 4 &&
				strcmp(isofile + strlen(isofile) - 4, ".cue") == 0)
			{
				/* Open the first FILE before replacing the original CUE handle. */
				FILE *new_cd_handle = fopen(filepath, "rb");

				if (new_cd_handle == NULL) {
					SysPrintf(".cue: could not reopen first FILE: %s\n",
						  filepath);
					fclose(fi);
					clear_track_table();
					return -1;
				}

				if (cdHandle != NULL)
					fclose(cdHandle);
				cdHandle = new_cd_handle;
			}
		}
	}

	if (ferror(fi)) {
		SysPrintf(".cue: read error\n");
		fclose(fi);
		clear_track_table();
		return -1;
	}

	fclose(fi);

	if (file_seen && !file_has_track) {
		SysPrintf(".cue: final FILE without TRACK\n");
		clear_track_table();
		return -1;
	}

	if (numtracks < 1) {
		clear_track_table();
		return -1;
	}

	return 0;
}

// this function tries to get the .ccd file of the given .img
// the necessary data is put into the ti (trackinformation)-array
static int parseccd(const char *isofile) {
	char			ccdname[MAXPATHLEN];
	FILE			*fi;
	char			linebuf[256];
	unsigned int	t;
	unsigned long	parsed_t;
	char			*endptr;
	int			mode;
	char			extra;
	int			have_mode = 0;
	int			have_index1 = 0;
	long			file_size;
	uint64_t		file_sectors;
	uint64_t		track_start;
	uint64_t		track_length;


	// copy name of the iso and change extension from .img to .ccd
	strncpy(ccdname, isofile, sizeof(ccdname));
	ccdname[MAXPATHLEN - 1] = '\0';
	if (strlen(ccdname) >= 4) {
		strcpy(ccdname + strlen(ccdname) - 4, ".ccd");
	}
	else {
		return -1;
	}

	if ((fi = fopen(ccdname, "r")) == NULL) {
		return -1;
	}

	clear_track_table();

	while (fgets(linebuf, sizeof(linebuf), fi) != NULL) {
		size_t line_len = strlen(linebuf);

		if (line_len > 0 && linebuf[line_len - 1] != '\n') {
			int next_char = fgetc(fi);

			if (next_char != EOF && next_char != '\n') {
				SysPrintf(".ccd: line exceeds parser buffer size\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			if (ferror(fi)) {
				SysPrintf(".ccd: read error\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
		}

		if (!strncmp(linebuf, "[TRACK", 6)){
			if ((numtracks >= 1 && (!have_mode || !have_index1)) ||
			    numtracks >= MAXTRACKS - 1) {
				SysPrintf(".ccd: incomplete or excessive track definition\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}
			numtracks++;
			have_mode = 0;
			have_index1 = 0;
		}
		else if (!strncmp(linebuf, "MODE=", 5)) {
			if (numtracks < 1 || have_mode ||
			    sscanf(linebuf, "MODE=%d %c", &mode, &extra) != 1 ||
			    (mode != 0 && mode != 1)) {
				SysPrintf(".ccd: invalid MODE value\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			ti[numtracks].type = (mode == 0) ? CDDA : DATA;
			have_mode = 1;
		}
		else if (!strncmp(linebuf, "INDEX 1=", 8)) {
			if (numtracks < 1 || have_index1 ||
			    linebuf[8] < '0' || linebuf[8] > '9') {
				SysPrintf(".ccd: invalid INDEX 1 value\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			errno = 0;
			parsed_t = strtoul(linebuf + 8, &endptr, 10);
			if (errno == ERANGE || endptr == linebuf + 8 ||
			    parsed_t > UINT_MAX - 2 * 75) {
				SysPrintf(".ccd: invalid INDEX 1 value\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			while (*endptr == ' ' || *endptr == '\t' ||
			       *endptr == '\r' || *endptr == '\n')
				endptr++;

			if (*endptr != '\0') {
				SysPrintf(".ccd: invalid INDEX 1 trailing data\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			t = (unsigned int)parsed_t;
			if (t > UINT32_MAX / 2352U) {
				SysPrintf(".ccd: INDEX 1 offset overflow\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			if (t + 2 * 75 >= 256U * 60U * 75U) {
				SysPrintf(".ccd: INDEX 1 exceeds MSF range\n");
				fclose(fi);
				clear_track_table();
				return -1;
			}

			sec2msf(t + 2 * 75, ti[numtracks].start);
			ti[numtracks].start_offset = t * 2352U;
			have_index1 = 1;

			// If we've already seen another track, this is its end
			if (numtracks > 1) {
				if (msf2sec(ti[numtracks].start) <=
				    msf2sec(ti[numtracks - 1].start)) {
					SysPrintf(".ccd: INDEX 1 before previous track\n");
					fclose(fi);
					clear_track_table();
					return -1;
				}

				t = msf2sec(ti[numtracks].start) -
				    msf2sec(ti[numtracks - 1].start);
				sec2msf(t, ti[numtracks - 1].length);
			}
		}
	}

	if (ferror(fi)) {
		SysPrintf(".ccd: read error\n");
		fclose(fi);
		clear_track_table();
		return -1;
	}

	fclose(fi);

	if (numtracks < 1 || !have_mode || !have_index1) {
		SysPrintf(".ccd: missing track definition, MODE or INDEX 1\n");
		clear_track_table();
		return -1;
	}

	// Fill out the last track's end based on size
	if (numtracks >= 1) {
		if (cdHandle == NULL || fseek(cdHandle, 0, SEEK_END) != 0) {
			SysPrintf(".ccd: cannot seek image file\n");
			clear_track_table();
			return -1;
		}

		file_size = ftell(cdHandle);
		if (file_size < 0 ||
		    file_size % CD_FRAMESIZE_RAW != 0) {
			SysPrintf(".ccd: invalid image file size\n");
			clear_track_table();
			return -1;
		}

		file_sectors = (uint64_t)file_size / CD_FRAMESIZE_RAW;
		if (msf2sec(ti[numtracks].start) < 2 * 75) {
			SysPrintf(".ccd: invalid last track start\n");
			clear_track_table();
			return -1;
		}

		track_start = msf2sec(ti[numtracks].start) - 2 * 75;
		if (file_sectors <= track_start) {
			SysPrintf(".ccd: image ends at or before last track start\n");
			clear_track_table();
			return -1;
		}

		track_length = file_sectors - track_start;
		if (track_length >= 256U * 60U * 75U) {
			SysPrintf(".ccd: last track length exceeds MSF range\n");
			clear_track_table();
			return -1;
		}

		t = (unsigned int)track_length;
		sec2msf(t, ti[numtracks].length);
	}

	return 0;
}

static int mds_read_at(FILE *fi, uint64_t offset, void *buffer,
                       size_t size, uint64_t file_size)
{
    if (offset > file_size || size > file_size - offset ||
        offset > LONG_MAX)
        return -1;

    if (fseek(fi, (long)offset, SEEK_SET) != 0)
        return -1;

    return fread(buffer, 1, size, fi) == size ? 0 : -1;
}

// this function tries to get the .mds file of the given .mdf
// the necessary data is put into the ti (trackinformation)-array
static int parsemds(const char *isofile) {
    char mdsname[MAXPATHLEN];
    FILE *fi;
    unsigned int i, value;
    unsigned short s;
    unsigned char marker, subchannel, start[3];
    uint64_t file_size, session_offset, track_offset;
    uint64_t extra_offset;
    unsigned int parsed_pregap_offset = 0;
    long end_pos;
    int has_subchannel = FALSE;

    strncpy(mdsname, isofile, sizeof(mdsname));
    mdsname[sizeof(mdsname) - 1] = '\0';

    if (strlen(mdsname) >= 4) {
        strcpy(mdsname + strlen(mdsname) - 4, ".mds");
    } else {
        return -1;
    }

    fi = fopen(mdsname, "rb");
    if (fi == NULL)
        return -1;

    clear_track_table();

    if (fseek(fi, 0, SEEK_END) != 0 ||
        (end_pos = ftell(fi)) < 0)
        goto error;

    file_size = (uint64_t)end_pos;

    if (mds_read_at(fi, 0, &value, sizeof(value), file_size) != 0)
        goto error;

    value = SWAP32(value);
    if (value != 0x4944454D)
        goto error;

    if (mds_read_at(fi, 0x50, &value, sizeof(value), file_size) != 0)
        goto error;

    session_offset = (uint64_t)SWAP32(value);

    if (mds_read_at(fi, session_offset + 14, &s, sizeof(s),
                    file_size) != 0)
        goto error;

    s = SWAP16(s);
    if (s < 1 || s > MAXTRACKS - 1)
        goto error;

    if (mds_read_at(fi, session_offset + 20, &value, sizeof(value),
                    file_size) != 0)
        goto error;

    track_offset = (uint64_t)SWAP32(value);

    /* Skip lead-in records, rejecting EOF or truncated records. */
    for (;;) {
        if (mds_read_at(fi, track_offset + 4, &marker, 1,
                        file_size) != 0)
            goto error;

        if (marker < 0xA0)
            break;

        track_offset += 0x50;
    }

    if (mds_read_at(fi, track_offset + 1, &subchannel, 1,
                    file_size) != 0)
        goto error;

    has_subchannel = (subchannel != 0);

    for (i = 1; i <= s; i++) {
        if (mds_read_at(fi, track_offset, &marker, 1,
                        file_size) != 0)
            goto error;

        if (mds_read_at(fi, track_offset + 9, start, sizeof(start),
                        file_size) != 0)
            goto error;

        if (mds_read_at(fi, track_offset + 12, &value, sizeof(value),
                        file_size) != 0)
            goto error;

        extra_offset = (uint64_t)SWAP32(value);

        if (mds_read_at(fi, track_offset + 0x28, &value,
                        sizeof(value), file_size) != 0)
            goto error;

        ti[i].start_offset = SWAP32(value);
        ti[i].type = (marker == 0xA9) ? CDDA : DATA;
        memcpy(ti[i].start, start, sizeof(start));

        if (mds_read_at(fi, extra_offset, &value, sizeof(value),
                        file_size) != 0)
            goto error;

        value = SWAP32(value);
        if (value != 0 && i > 1)
            parsed_pregap_offset = msf2sec(ti[i].start);

        if (mds_read_at(fi, extra_offset + 4, &value, sizeof(value),
                        file_size) != 0)
            goto error;

        value = SWAP32(value);
        sec2msf(value, ti[i].length);

        track_offset += 0x50;
    }

    fclose(fi);

    numtracks = s;
    subChanMixed = has_subchannel ? TRUE : FALSE;
    subChanRaw = has_subchannel ? TRUE : FALSE;
    pregapOffset = parsed_pregap_offset;

    return 0;

error:
    fclose(fi);
    clear_track_table();
    subChanMixed = FALSE;
    subChanRaw = FALSE;
    pregapOffset = 0;
    return -1;
}


/* Read PBP data only when the complete range is inside the image. */
static int pbp_read_at(FILE *fi, uint64_t offset, void *buffer,
                       size_t size, uint64_t file_size)
{
    if (offset > file_size || (uint64_t)size > file_size - offset ||
        offset > LONG_MAX)
        return -1;

    if (fseek(fi, (long)offset, SEEK_SET) != 0)
        return -1;

    return fread(buffer, 1, size, fi) == size ? 0 : -1;
}

/* Convert one valid BCD byte without accepting invalid nibbles. */
static int pbp_bcd_value(unsigned char b, unsigned int maximum,
                         unsigned int *value)
{
    unsigned int hi = b >> 4;
    unsigned int lo = b & 0x0f;
    unsigned int result;

    if (hi > 9 || lo > 9)
        return -1;

    result = hi * 10 + lo;
    if (result > maximum)
        return -1;

    *value = result;
    return 0;
}

/* Convert a three-byte BCD MSF value to sectors. */
static int pbp_msf_to_sectors(const unsigned char msf[3],
                              uint64_t *sectors)
{
    unsigned int minute, second, frame;

    if (pbp_bcd_value(msf[0], 99, &minute) != 0 ||
        pbp_bcd_value(msf[1], 59, &second) != 0 ||
        pbp_bcd_value(msf[2], 74, &frame) != 0)
        return -1;

    *sectors = ((uint64_t)minute * 60 + second) * 75 + frame;
    return 0;
}

static int handlepbp(const char *isofile)
{
    struct {
        unsigned int sig;
        unsigned int dontcare[8];
        unsigned int psar_offs;
    } pbp_hdr;

    struct {
        unsigned char type;
        unsigned char pad0;
        unsigned char track;
        unsigned char index0[3];
        unsigned char pad1;
        unsigned char index1[3];
    } toc_entry;

    struct {
        unsigned int offset;
        unsigned int size;
        unsigned int dontcare[6];
    } index_entry;

    char psar_sig[11];
    uint64_t file_size, psisoimg_offs, toc_offset;
    uint64_t cd_length, previous_start = 0;
    uint64_t track_start, track_offset, last_track_offset = 0;
    uint64_t cdimg_base, block_start, block_end, previous_end;
    uint64_t index_offset, sentinel;
    unsigned int offsettab[8];
    unsigned int track_count, multidisk_count = 1;
    unsigned int selected_disk = 0;
    unsigned int i, valid_blocks = 0;
    const char *ext = NULL;

    if (strlen(isofile) >= 4)
        ext = isofile + strlen(isofile) - 4;

    if (ext == NULL ||
        (strcmp(ext, ".pbp") != 0 && strcmp(ext, ".PBP") != 0))
        return -1;

    clear_track_table();

    if (cdHandle == NULL ||
        fseek(cdHandle, 0, SEEK_END) != 0)
        goto fail_io;

    {
        long end_pos = ftell(cdHandle);
        if (end_pos < 0)
            goto fail_io;
        file_size = (uint64_t)end_pos;
    }

    if (pbp_read_at(cdHandle, 0, &pbp_hdr, sizeof(pbp_hdr),
                    file_size) != 0) {
        SysPrintf("failed to read PBP header\n");
        goto fail_io;
    }

    /* PBP magic is the byte sequence 00 50 42 50. */
    if (pbp_hdr.sig != 0x50425000U) {
        SysPrintf("invalid PBP signature\n");
        goto fail_io;
    }

    psisoimg_offs = pbp_hdr.psar_offs;

    if (pbp_read_at(cdHandle, psisoimg_offs, psar_sig, 10,
                    file_size) != 0)
        goto fail_io;
    psar_sig[10] = 0;

    if (strcmp(psar_sig, "PSTITLEIMG") == 0) {
        uint64_t offset_table_pos;

        if (psisoimg_offs > UINT64_MAX - 0x200)
            goto fail_io;

        offset_table_pos = psisoimg_offs + 0x200;

        if (pbp_read_at(cdHandle, offset_table_pos, offsettab,
                        sizeof(offsettab), file_size) != 0) {
            SysPrintf("failed to read PBP multidisk offset table\n");
            goto fail_io;
        }

        for (i = 0; i < 8; i++) {
            if (offsettab[i] == 0)
                break;

            if ((uint64_t)offsettab[i] > UINT64_MAX - psisoimg_offs)
                goto fail_io;

            if (psisoimg_offs + offsettab[i] > file_size ||
                file_size - (psisoimg_offs + offsettab[i]) < 10)
                goto fail_io;
        }

        multidisk_count = i;
        if (multidisk_count == 0) {
            SysPrintf("multidisk PBP contains no images\n");
            goto fail_io;
        }

        if (cdrIsoMultidiskSelect < multidisk_count)
            selected_disk = cdrIsoMultidiskSelect;

        psisoimg_offs += offsettab[selected_disk];

        if (pbp_read_at(cdHandle, psisoimg_offs, psar_sig, 10,
                        file_size) != 0)
            goto fail_io;
        psar_sig[10] = 0;
    }

    if (strcmp(psar_sig, "PSISOIMG00") != 0) {
        SysPrintf("invalid PBP PSAR image signature\n");
        goto fail_io;
    }

    if (psisoimg_offs > UINT64_MAX - 0x800)
        goto fail_io;

    toc_offset = psisoimg_offs + 0x800;

    /* First TOC entry is reserved; second contains track count. */
    if (toc_offset > UINT64_MAX - sizeof(toc_entry))
        goto fail_io;
    toc_offset += sizeof(toc_entry);

    if (pbp_read_at(cdHandle, toc_offset, &toc_entry,
                    sizeof(toc_entry), file_size) != 0) {
        SysPrintf("failed to read PBP track-count entry\n");
        goto fail_io;
    }

    if (pbp_bcd_value(toc_entry.index1[0], MAXTRACKS - 1,
                      &track_count) != 0 ||
        track_count == 0) {
        SysPrintf("invalid PBP track count\n");
        goto fail_io;
    }

    toc_offset += sizeof(toc_entry);

    if (pbp_read_at(cdHandle, toc_offset, &toc_entry,
                    sizeof(toc_entry), file_size) != 0) {
        SysPrintf("failed to read PBP disc-length entry\n");
        goto fail_io;
    }

    if (pbp_msf_to_sectors(toc_entry.index1, &cd_length) != 0 ||
        cd_length == 0) {
        SysPrintf("invalid PBP disc length\n");
        goto fail_io;
    }

    toc_offset += sizeof(toc_entry);

    for (i = 1; i <= track_count; i++) {
        uint64_t length;

        if (pbp_read_at(cdHandle, toc_offset, &toc_entry,
                        sizeof(toc_entry), file_size) != 0) {
            SysPrintf("failed to read PBP track entry %u\n", i);
            goto fail_io;
        }

        if (pbp_msf_to_sectors(toc_entry.index0,
                               &track_offset) != 0 ||
            pbp_msf_to_sectors(toc_entry.index1,
                               &track_start) != 0) {
            SysPrintf("invalid PBP MSF in track %u\n", i);
            goto fail_io;
        }

        if (track_offset > UINT_MAX / CD_FRAMESIZE_RAW ||
            track_start > cd_length ||
            (i > 1 && track_start <= previous_start)) {
            SysPrintf("inconsistent PBP track position %u\n", i);
            goto fail_io;
        }

        last_track_offset = track_offset;

        ti[i].type = (toc_entry.type == 1) ? CDDA : DATA;
        ti[i].start_offset =
            (unsigned int)(track_offset * CD_FRAMESIZE_RAW);

        sec2msf((unsigned int)track_start, ti[i].start);

        if (i > 1) {
            length = track_start - previous_start;
            if (length > UINT_MAX)
                goto fail_io;
            sec2msf((unsigned int)length, ti[i - 1].length);
        }

        previous_start = track_start;
        toc_offset += sizeof(toc_entry);
    }

    if (cd_length < last_track_offset ||
        cd_length - last_track_offset > UINT_MAX)
        goto fail_io;

    sec2msf((unsigned int)(cd_length - last_track_offset),
            ti[track_count].length);

    if (psisoimg_offs > UINT64_MAX - 0x4000 ||
        psisoimg_offs > UINT64_MAX - 0x100000)
        goto fail_io;

    index_offset = psisoimg_offs + 0x4000;
    cdimg_base = psisoimg_offs + 0x100000;

    if (cdimg_base > file_size || cdimg_base > 0x7fffffffU)
        goto fail_io;

    compr_img = calloc(1, sizeof(*compr_img));
    if (compr_img == NULL)
        goto fail_io;

    compr_img->block_shift = 4;
    compr_img->current_block = (unsigned int)-1;
    compr_img->index_len =
        (0x100000 - 0x4000) / sizeof(index_entry);

    compr_img->index_table = malloc(
        ((size_t)compr_img->index_len + 1) *
        sizeof(compr_img->index_table[0]));

    if (compr_img->index_table == NULL)
        goto fail_io;

    previous_end = cdimg_base;

    for (i = 0; i < compr_img->index_len; i++) {
        uint64_t entry_offset;

        entry_offset = index_offset +
            (uint64_t)i * sizeof(index_entry);

        if (pbp_read_at(cdHandle, entry_offset, &index_entry,
                        sizeof(index_entry), file_size) != 0) {
            SysPrintf("failed to read PBP index entry %u\n", i);
            goto fail_io;
        }

        if (index_entry.size == 0) {
            sentinel = cdimg_base + index_entry.offset;

            if (sentinel < previous_end ||
                sentinel > file_size ||
                sentinel > 0x7fffffffU)
                goto fail_io;

            break;
        }

        if ((uint64_t)index_entry.offset >
            UINT64_MAX - cdimg_base)
            goto fail_io;

        block_start = cdimg_base + index_entry.offset;

        if ((uint64_t)index_entry.size >
            UINT64_MAX - block_start)
            goto fail_io;

        block_end = block_start + index_entry.size;

        if (block_start < previous_end ||
            block_end > file_size ||
            block_end > 0x7fffffffU)
            goto fail_io;

        compr_img->index_table[i] = (unsigned int)block_start;
        previous_end = block_end;
        valid_blocks++;
    }

    if (valid_blocks == 0)
        goto fail_io;

    /* A full index has no zero-size terminator. */
    if (i == compr_img->index_len)
        sentinel = previous_end;

    if (sentinel < previous_end ||
        sentinel > file_size ||
        sentinel > 0x7fffffffU)
        goto fail_io;

    compr_img->index_table[valid_blocks] = (unsigned int)sentinel;
    compr_img->index_len = valid_blocks;

    cdrIsoMultidiskCount = multidisk_count;
    cdrIsoMultidiskSelect = selected_disk;
    numtracks = (int)track_count;

    return 0;

fail_io:
    if (compr_img != NULL) {
        free(compr_img->index_table);
        compr_img->index_table = NULL;
        free(compr_img);
        compr_img = NULL;
    }

    clear_track_table();
    return -1;
}

static int handlecbin(const char *isofile) {
    struct
    {
        char magic[4];
        unsigned int header_size;
        unsigned long long total_bytes;
        unsigned int block_size;
        unsigned char ver;
        unsigned char align;
        unsigned char rsv_06[2];
    } ciso_hdr;
    const char *ext = NULL;
    uint64_t file_size, table_offset, table_bytes;
    uint64_t block_count, previous_offset = 0;
    unsigned int i;
    long file_size_long;

    if (strlen(isofile) >= 5)
        ext = isofile + strlen(isofile) - 5;
    if (ext == NULL ||
        (strcasecmp(ext + 1, ".cbn") != 0 && strcasecmp(ext, ".cbin") != 0))
        return -1;

    if (cdHandle == NULL || fseek(cdHandle, 0, SEEK_END) != 0)
        goto fail_io;

    file_size_long = ftell(cdHandle);
    if (file_size_long < 0 || fseek(cdHandle, 0, SEEK_SET) != 0)
        goto fail_io;
    file_size = (uint64_t)file_size_long;

    if (fread(&ciso_hdr, 1, sizeof(ciso_hdr), cdHandle) != sizeof(ciso_hdr)) {
        SysPrintf("failed to read ciso header\n");
        goto fail_io;
    }

    if (memcmp(ciso_hdr.magic, "CISO", 4) != 0 ||
        ciso_hdr.ver != 1 ||
        ciso_hdr.block_size != CD_FRAMESIZE_RAW ||
        ciso_hdr.total_bytes == 0 ||
        ciso_hdr.total_bytes % CD_FRAMESIZE_RAW != 0 ||
        ciso_hdr.align >= 32) {
        SysPrintf("bad or unsupported ciso header\n");
        goto fail_io;
    }

    table_offset = ciso_hdr.header_size == 0 ? sizeof(ciso_hdr) :
        (uint64_t)ciso_hdr.header_size;

    if (table_offset < sizeof(ciso_hdr) || table_offset > file_size)
        goto fail_io;

    block_count = ciso_hdr.total_bytes / ciso_hdr.block_size;

    if (block_count == 0 || block_count > INT_MAX ||
        block_count > UINT_MAX ||
        block_count + 1 > SIZE_MAX / sizeof(unsigned int))
        goto fail_io;

    table_bytes = (block_count + 1) * sizeof(unsigned int);

    if (table_bytes > file_size - table_offset ||
        table_offset > LONG_MAX ||
        fseek(cdHandle, (long)table_offset, SEEK_SET) != 0)
        goto fail_io;

    compr_img = calloc(1, sizeof(*compr_img));
    if (compr_img == NULL)
        goto fail_io;

    compr_img->block_shift = 0;
    compr_img->current_block = (unsigned int)-1;
    compr_img->index_table = malloc((size_t)table_bytes);

    if (compr_img->index_table == NULL)
        goto fail_io;

    if (fread(compr_img->index_table, sizeof(unsigned int),
              (size_t)(block_count + 1), cdHandle) !=
              (size_t)(block_count + 1)) {
        SysPrintf("failed to read ciso index table\n");
        goto fail_io;
    }

    for (i = 0; (uint64_t)i <= block_count; i++) {
        uint32_t entry = (uint32_t)compr_img->index_table[i];
        uint32_t plain = entry & 0x80000000U;
        uint64_t raw_offset = entry & 0x7fffffffU;
        uint64_t offset;

        if (raw_offset > (UINT64_MAX >> ciso_hdr.align))
            goto fail_io;

        offset = raw_offset << ciso_hdr.align;

        if (offset > file_size || offset > 0x7fffffffU ||
            (i == 0 && offset < table_offset + table_bytes) ||
            (i != 0 && offset <= previous_offset)) {
            SysPrintf("invalid ciso index offset at entry %u\n", i);
            goto fail_io;
        }

        compr_img->index_table[i] = (unsigned int)offset | plain;
        previous_offset = offset;
    }

    compr_img->index_len = (unsigned int)block_count;
    return 0;

fail_io:
    if (compr_img != NULL) {
        free(compr_img->index_table);
        compr_img->index_table = NULL;
        free(compr_img);
        compr_img = NULL;
    }

    return -1;
}

static int opensubfile(const char *isoname) {
	char		subname[MAXPATHLEN];

	// copy name of the iso and change extension from .img to .sub
	strncpy(subname, isoname, sizeof(subname));
	subname[MAXPATHLEN - 1] = '\0';

	if (strlen(subname) >= 4) {
		strcpy(subname + strlen(subname) - 4, ".sub");
	}

	subHandle = fopen(subname, "rb");
	if (subHandle != NULL) {
		return 0;
	}

	if (strlen(subname) >= 8) {
		strcpy(subname + strlen(subname) - 8, ".sub");
	}

	subHandle = fopen(subname, "rb");
	if (subHandle == NULL) {
		return -1;
	}

	return 0;
}

static int opensbifile(const char *isoname) {
	char		sbiname[MAXPATHLEN];

	strncpy(sbiname, isoname, sizeof(sbiname));
	sbiname[MAXPATHLEN - 1] = '\0';
	if (strlen(sbiname) >= 4) {
		strcpy(sbiname + strlen(sbiname) - 4, ".sbi");
	}
	else {
		return -1;
	}

	return LoadSBI(sbiname);
}

static int cdread_normal(FILE *f, unsigned int base, void *dest, int sector)
{
	if (fseek(f, base + sector * CD_FRAMESIZE_RAW, SEEK_SET) != 0)
		return -1;

	if (fread(dest, 1, CD_FRAMESIZE_RAW, f) != CD_FRAMESIZE_RAW)
		return -1;

	return CD_FRAMESIZE_RAW;
}

/* Read one physical frame from a CHD image.
 * frame is an absolute 2448-byte frame index, not a byte offset. */
static int chd_read_frame(uint64_t frame, void *dest)
{
	uint64_t byte_offset;
	uint64_t hunk_offset;
	uint64_t hunk_index;
	uint32_t hunk;
	uint32_t offset;
	chd_error err;

	if (!chdActive || chdHandle == NULL || chdHeader == NULL ||
	    chdHunkBuffer == NULL || dest == NULL)
		return -1;

	if (chdHeader->unitbytes != CD_FRAME_SIZE ||
	    chdHeader->hunkbytes == 0 ||
	    chdHeader->hunkbytes % CD_FRAME_SIZE != 0)
		return -1;

	if (frame >= chdHeader->logicalbytes / CD_FRAME_SIZE)
		return -1;

	byte_offset = frame * CD_FRAME_SIZE;
	hunk_index = byte_offset / chdHeader->hunkbytes;
	hunk_offset = byte_offset % chdHeader->hunkbytes;

	if (hunk_index >= chdHeader->totalhunks ||
	    hunk_index > UINT32_MAX ||
	    hunk_offset + CD_FRAME_SIZE > chdHeader->hunkbytes)
		return -1;

	hunk = (uint32_t)hunk_index;

	if (chdCachedHunk != hunk) {
		err = chd_read(chdHandle, hunk, chdHunkBuffer);
		if (err != CHDERR_NONE) {
			chdCachedHunk = UINT32_MAX;
			return -1;
		}
		chdCachedHunk = hunk;
	}

	offset = (uint32_t)hunk_offset;
	memcpy(dest, chdHunkBuffer + offset, CD_FRAMESIZE_RAW);
	memcpy(subbuffer,
	       chdHunkBuffer + offset + CD_FRAMESIZE_RAW,
	       SUB_FRAMESIZE);

	return CD_FRAMESIZE_RAW;
}

/* Resolve an absolute CD sector (including the 150-sector lead-in bias).
 * Return 0 for stored data, 1 for a virtual gap, and -1 for an invalid address. */
static int chd_map_sector(uint64_t absolute_sector, uint64_t *frame,
                          int *subcode_type, int *track_index)
{
	uint64_t lba;
	int i;

	if (!chdActive || frame == NULL || subcode_type == NULL ||
	    track_index == NULL || absolute_sector < 150)
		return -1;

	lba = absolute_sector - 150;

	for (i = 1; i <= numtracks; i++) {
		const struct trackinfo *track = &ti[i];

		if (lba >= track->chd_logical_begin &&
		    lba < track->chd_logical_start) {
			*track_index = i;
			*subcode_type = track->chd_pgsub_type;

			if (!track->chd_pregap_stored)
				return 1;

			*frame = track->chd_frame_offset +
			         (lba - track->chd_logical_begin);
			return 0;
		}

		/* GD-ROM PAD frames are reserved but are not valid track data. */
		if (lba >= track->chd_logical_data_end &&
		    lba < track->chd_logical_end) {
			*track_index = i;
			*subcode_type = CD_SUB_NONE;
			return 1;
		}

		if (lba >= track->chd_logical_start &&
		    lba < track->chd_logical_end) {
			*track_index = i;
			*subcode_type = track->chd_subtype_type;
			*frame = track->chd_frame_offset +
			         (lba - (track->chd_pregap_stored ?
			                 track->chd_logical_begin :
			                 track->chd_logical_start));
			return 0;
		}

		if (lba >= track->chd_logical_end &&
		    lba < track->chd_logical_end + track->chd_postgap) {
			*track_index = i;
			*subcode_type = CD_SUB_NONE;
			return 1;
		}
	}

	return -1;
}

static int cdread_sub_mixed(FILE *f, unsigned int base, void *dest, int sector)
{
	if (fseek(f, base + sector * (CD_FRAMESIZE_RAW + SUB_FRAMESIZE),
	          SEEK_SET) != 0)
		return -1;

	if (fread(dest, 1, CD_FRAMESIZE_RAW, f) != CD_FRAMESIZE_RAW)
		return -1;

	if (fread(subbuffer, 1, SUB_FRAMESIZE, f) != SUB_FRAMESIZE)
		return -1;

	if (subChanRaw) DecodeRawSubData();

	return CD_FRAMESIZE_RAW;
}

static int pcsxr_uncompress2(void *out, unsigned long *out_size, void *in, unsigned long in_size)
{
	static z_stream z;
	int ret = 0;

	if (z.zalloc == NULL) {
		// XXX: one-time leak here..
		z.next_in = Z_NULL;
		z.avail_in = 0;
		z.zalloc = Z_NULL;
		z.zfree = Z_NULL;
		z.opaque = Z_NULL;
		ret = inflateInit2(&z, -15);
	}
	else
		ret = inflateReset(&z);
	if (ret != Z_OK)
		return ret;

	z.next_in = in;
	z.avail_in = in_size;
	z.next_out = out;
	z.avail_out = *out_size;

	ret = inflate(&z, Z_NO_FLUSH);
	//inflateEnd(&z);

	*out_size -= z.avail_out;
	return ret == 1 ? 0 : ret;
}

static int cdread_compressed(FILE *f, unsigned int base, void *dest, int sector)
{
	unsigned long cdbuffer_size, cdbuffer_size_expect;
	unsigned int start_byte, size;
	int is_compressed;
	int ret, block;

	{
		int64_t adjusted_sector;
		uint64_t sector_limit;

		if (compr_img == NULL)
			return -1;

		if (compr_img->index_table == NULL || sector < 0 ||
		    compr_img->block_shift >= 32 || compr_img->index_len == 0) {
			SysPrintf("invalid compressed image sector\n");
			goto read_error;
		}

		adjusted_sector = (int64_t)sector +
			(int64_t)(base / CD_FRAMESIZE_RAW);

		if (adjusted_sector < 0 || adjusted_sector > INT_MAX) {
			SysPrintf("compressed image sector overflow\n");
			goto read_error;
		}

		sector = (int)adjusted_sector;
		sector_limit = (uint64_t)compr_img->index_len <<
			compr_img->block_shift;

		if ((uint64_t)(unsigned int)sector >= sector_limit) {
			SysPrintf("sector %d is past img end\n", sector);
			goto read_error;
		}

		block = (unsigned int)sector >> compr_img->block_shift;
		compr_img->sector_in_blk = (unsigned int)sector &
			((1U << compr_img->block_shift) - 1U);
	}

	if (block == compr_img->current_block) {
		//printf("hit sect %d\n", sector);
		goto finish;
	}

	start_byte = compr_img->index_table[block] & 0x7fffffff;
	if (fseek(cdHandle, start_byte, SEEK_SET) != 0) {
		SysPrintf("seek error for block %d at %x: ",
			block, start_byte);
		perror(NULL);
		goto read_error;
	}

	is_compressed = !(compr_img->index_table[block] & 0x80000000);
	size = (compr_img->index_table[block + 1] & 0x7fffffff) - start_byte;
	if (size > sizeof(compr_img->buff_compressed)) {
		SysPrintf("block %d is too large: %u\n", block, size);
		goto read_error;
	}

	if (fread(is_compressed ? compr_img->buff_compressed : compr_img->buff_raw[0],
				1, size, cdHandle) != size) {
		SysPrintf("read error for block %d at %x: ", block, start_byte);
		perror(NULL);
		goto read_error;
	}

	if (is_compressed) {
		cdbuffer_size_expect = sizeof(compr_img->buff_raw[0]) << compr_img->block_shift;
		cdbuffer_size = cdbuffer_size_expect;
		ret = pcsxr_uncompress2(compr_img->buff_raw[0], &cdbuffer_size, compr_img->buff_compressed, size);
		if (ret != 0) {
			SysPrintf("uncompress failed with %d for block %d, sector %d\n",
					ret, block, sector);
			goto read_error;
		}
		if (cdbuffer_size != cdbuffer_size_expect) {
			SysPrintf("invalid decompressed block size: %lu != %lu, sector %d\n",
					cdbuffer_size, cdbuffer_size_expect, sector);
			goto read_error;
		}
	}

	// done at last!
	compr_img->current_block = block;

finish:
	if (dest != cdbuffer) // copy avoid HACK
		memcpy(dest, compr_img->buff_raw[compr_img->sector_in_blk],
			CD_FRAMESIZE_RAW);
	return CD_FRAMESIZE_RAW;

read_error:
	compr_img->current_block = (unsigned int)-1;
	memset(compr_img->buff_raw, 0, sizeof(compr_img->buff_raw));
	return -1;
}

static int cdread_2048(FILE *f, unsigned int base, void *dest, int sector)
{
	if (fseek(f, base + sector * 2048, SEEK_SET) != 0)
		return -1;

	if (fread((char *)dest + 12 * 2, 1, 2048, f) != 2048)
		return -1;

	// not really necessary, fake mode 2 header
	memset(cdbuffer, 0, 12 * 2);
	sec2msf(sector + 2 * 75, (char *)&cdbuffer[12]);
	cdbuffer[12 + 3] = 1;

	return CD_FRAMESIZE_RAW;
}

/* Adapted from ecm.c:unecmify() (C) Neill Corlett */
//TODO: move this func to ecm.h

#ifdef HAVE_LIBARCHIVE
extern FILE *cdimage_buffer;
#endif

/*
 * Read one encoded sector of type 1, 2 or 3.
 * Types 2/3 expose only the 2336-byte payload at offset 0x10;
 * type 1 exposes the complete 2352-byte sector. Reconstruction
 * is optional so callers can inspect encoded data without ECC work.
 */
static int ecm_read_unit(FILE *f, int type, u8 *buffer, boolean reconstruct)
{
    if (f == NULL || buffer == NULL)
        return -1;

    if (type == 1) {
        if (fread(buffer + 0x0c, 1, 3, f) != 3 ||
            fread(buffer + 0x10, 1, 0x800, f) != 0x800)
            return -1;
    }
    else if (type == 2 || type == 3) {
        size_t size = type == 2 ? 0x804 : 0x918;

        if (fread(buffer + 0x14, 1, size, f) != size)
            return -1;
    }
    else {
        return -1;
    }

    if (reconstruct)
        reconstruct_sector(buffer, type);

    return 0;
}

/* Indexed reads use the checksum-validated ECM record map. */
static int ecm_index_read_range(ECMContext *ctx, FILE *f,
                                uint64_t offset, void *dest, size_t length);

/* Per-file ECM decoder; the legacy decoder remains available for archives. */
static int cdread_ecm_decode_ctx(ECMContext *ctx, FILE *f,
                                 unsigned int base, void *dest, int sector)
{
	u8 buffer[CD_FRAMESIZE_RAW];
	uint64_t output_bytes = 0;
	uint32_t checksum = 0;
	boolean writing;
	int type = 0;

	if (ctx == NULL || f == NULL || !ctx->detected ||
	    ctx->read_func_o == NULL || sector < 0)
		return -1;

	/*
	 * Normal playback reads the indexed source, not the reference cache.
	 * The full-image pass must finish checksum validation before playback.
	 * Base is a byte offset; sector is relative to that base.
	 * Preserve the cache reader's bounds and 2352-byte return contract.
	 */
	if (sector != INT_MAX) {
		uint64_t offset;

		if (ctx->decoded_sectors == 0 || dest == NULL ||
		    base > ctx->logical_size ||
		    (uint64_t)sector >=
		        (ctx->logical_size - base) / CD_FRAMESIZE_RAW)
			return -1;

		offset = (uint64_t)base + (uint64_t)sector * CD_FRAMESIZE_RAW;
		if (ecm_index_read_range(ctx, f, offset, dest,
		                         CD_FRAMESIZE_RAW) != 0)
			return -1;

		return CD_FRAMESIZE_RAW;
	}


	/* INT_MAX is reserved for the two full-image passes. */
	writing = ctx->decoded_sectors != 0;

	if (fseek(f, ECM_HEADER_SIZE, SEEK_SET) != 0)
		return -1;

	if (writing && ecm_cache_seek(&ctx->decoded_cache, 0) != 0)
		return -1;

	for (;;) {
		uint32_t count;
		unsigned int bits = 5;
		int c = fgetc(f);

		if (c == EOF)
			goto error;

		type = c & 3;
		count = (c >> 2) & 0x1f;

		while (c & 0x80) {
			c = fgetc(f);
			if (c == EOF || bits >= 32)
				goto error;

			if ((uint32_t)(c & 0x7f) > (UINT32_MAX >> bits))
				goto error;

			count |= (uint32_t)(c & 0x7f) << bits;
			bits += 7;
		}

		if (count == UINT32_MAX)
			break;

		count++;

		while (count != 0) {
			size_t input_size;
			size_t output_size;

			switch (type) {
			case 0:
				input_size = count > sizeof(buffer)
					? sizeof(buffer) : count;
				output_size = input_size;
				break;
			case 1:
				input_size = 3 + 0x800;
				output_size = CD_FRAMESIZE_RAW;
				break;
			case 2:
				input_size = 0x804;
				output_size = 0x920;
				break;
			case 3:
				input_size = 0x918;
				output_size = 0x920;
				break;
			default:
				goto error;
			}

			if (output_bytes + output_size > UINT32_MAX)
				goto error;

			if (type == 0) {
				if (fread(buffer, 1, input_size, f) != input_size)
					goto error;
				count -= (uint32_t)input_size;
			}
			else {
				if (ecm_read_unit(f, type, buffer, writing) != 0)
					goto error;

				count--;
			}

			/* UNECM checksums the reconstructed output, not the
			 * compressed input. Mode 2 stores only bytes 0x10..0x92f.
			 * The sizing pass does not reconstruct sectors.
			 */
			if (writing)
				checksum = edc_compute(checksum,
					(type == 2 || type == 3)
					? buffer + 0x10 : buffer, output_size);

			if (writing &&
			    ecm_cache_write(&ctx->decoded_cache,
					    (type == 2 || type == 3)
					    ? buffer + 0x10 : buffer,
					    output_size) != 0)
				goto error;

			output_bytes += output_size;
		}
	}

	/* The terminator is followed by a little-endian EDC checksum.
	 * Reject truncated streams in either pass and mismatched output
	 * before publishing the completed cache to the CD reader.
	 */
	{
		u8 stored[4];
		if (fread(stored, 1, sizeof(stored), f) != sizeof(stored))
			goto error;
		if (writing && get32lsb(stored) != checksum) {
			fprintf(stderr, "ECM checksum mismatch: %08x != %08x\n",
			        (unsigned int)checksum,
			        (unsigned int)get32lsb(stored));
			goto error;
		}
	}

	/* The decoded CD image must contain complete raw sectors. */
	if (output_bytes == 0 || output_bytes % CD_FRAMESIZE_RAW != 0)
		goto error;

	if (writing) {
		if (ecm_cache_flush(&ctx->decoded_cache) != 0 ||
		    ctx->decoded_cache.position != output_bytes)
			goto error;
	}

	ctx->len_decoded_buffer = (u32)output_bytes;
	ctx->sector_count = (u32)(output_bytes / CD_FRAMESIZE_RAW);

	if (writing)
		ctx->decoded_sectors = ctx->sector_count;

	return 0;

error:
	fprintf(stderr,
	        "ECM contextual decoder: type=%d bytes=%llu "
	        "filepos=%ld writing=%d\n",
	        type, (unsigned long long)output_bytes,
	        ftell(f), writing);
	return -1;
}

static int is_ecm_filename(const char *isoname)
{
	size_t name_len;

	if (isoname == NULL)
		return FALSE;

	name_len = strlen(isoname);
	return name_len >= 4 &&
	       strcmp(isoname + name_len - 4, ".ecm") == 0;
}

/*
 * Index ECM records without reconstructing their sectors.
 * The cache-fill pass remains responsible for sector decoding and checksum
 * verification; this pass validates record boundaries and decoded length.
 */
static int ecm_build_index(FILE *f, ECMContext *ctx)
{
    ECMIndexEntry *entries = NULL;
    size_t used = 0, capacity = 0;
    uint64_t logical = 0;
    int64_t file_size;

    if (f == NULL || ctx == NULL)
        return -1;
    if (ecm_file_seek(f, 0, SEEK_END) != 0)
        return -1;

    file_size = ecm_file_tell(f);
    if (file_size < ECM_HEADER_SIZE ||
        ecm_file_seek(f, ECM_HEADER_SIZE, SEEK_SET) != 0)
        return -1;

    for (;;) {
        uint32_t count;
        unsigned int bits = 5;
        int ch = fgetc(f);
        int type;
        uint32_t input_unit, output_unit;
        int64_t position;
        uint64_t physical, input_size, output_size, end;

        if (ch == EOF)
            goto error;

        type = ch & 3;
        count = ((uint32_t)ch >> 2) & 0x1f;

        while (ch & 0x80) {
            ch = fgetc(f);
            if (ch == EOF || bits >= 32)
                goto error;
            if ((uint32_t)(ch & 0x7f) > (UINT32_MAX >> bits))
                goto error;
            count |= (uint32_t)(ch & 0x7f) << bits;
            bits += 7;
        }

        if (count == UINT32_MAX)
            break;
        count++;

        switch (type) {
        case 0: input_unit = output_unit = 1; break;
        case 1: input_unit = 3 + 0x800; output_unit = CD_FRAMESIZE_RAW; break;
        case 2: input_unit = 0x804; output_unit = 0x920; break;
        case 3: input_unit = 0x918; output_unit = 0x920; break;
        default: goto error;
        }

        position = ecm_file_tell(f);
        if (position < 0 ||
            (uint64_t)count > UINT64_MAX / input_unit ||
            (uint64_t)count > UINT64_MAX / output_unit)
            goto error;

        physical = (uint64_t)position;
        input_size = (uint64_t)count * input_unit;
        output_size = (uint64_t)count * output_unit;

        if (physical > (uint64_t)file_size ||
            input_size > (uint64_t)file_size - physical ||
            logical > UINT32_MAX ||
            output_size > (uint64_t)UINT32_MAX - logical)
            goto error;

        if (used == capacity) {
            size_t next = capacity ? capacity * 2 : 64;
            ECMIndexEntry *grown;
            if (next < capacity || next > SIZE_MAX / sizeof(*entries))
                goto error;
            grown = realloc(entries, next * sizeof(*entries));
            if (grown == NULL)
                goto error;
            entries = grown;
            capacity = next;
        }

        entries[used].type = (uint8_t)type;
        entries[used].logical_offset = logical;
        entries[used].physical_offset = physical;
        entries[used].unit_count = count;
        entries[used].input_unit_size = input_unit;
        entries[used].output_unit_size = output_unit;
        entries[used].output_size = output_size;
        used++;

        logical += output_size;
        end = physical + input_size;
        if (ecm_file_seek(f, (int64_t)end, SEEK_SET) != 0)
            goto error;
    }

    /* Four checksum bytes follow the terminator, as in the decoder. */
    {
        unsigned char checksum[4];
        if (fread(checksum, 1, sizeof(checksum), f) != sizeof(checksum))
            goto error;
    }

    if (logical == 0 || logical % CD_FRAMESIZE_RAW != 0 ||
        logical / CD_FRAMESIZE_RAW > INT_MAX ||
        ecm_file_seek(f, ECM_HEADER_SIZE, SEEK_SET) != 0)
        goto error;

    ecm_index_destroy(ctx);
    ctx->index = entries;
    ctx->index_count = used;
    ctx->logical_size = logical;
    ctx->len_decoded_buffer = (u32)logical;
    ctx->sector_count = (u32)(logical / CD_FRAMESIZE_RAW);
    return 0;

error:
    free(entries);
    return -1;
}

/*
 * Read a logical byte range from indexed ECM records.
 * Record boundaries need not coincide with CD sector boundaries.
 * Types 2/3 contribute only bytes 0x10..0x92f of the reconstructed
 * sector; type 0 contains literal bytes. The caller must validate
 * the complete image checksum separately before trusting the data.
 */
static int ecm_index_read_range(ECMContext *ctx, FILE *f,
                                uint64_t offset, void *dest, size_t length)
{
    u8 buffer[CD_FRAMESIZE_RAW];
    u8 *out = dest;

    if (ctx == NULL || f == NULL || dest == NULL ||
        ctx->index == NULL || offset > ctx->logical_size ||
        (uint64_t)length > ctx->logical_size - offset)
        return -1;

    while (length != 0) {
        size_t lo = 0, hi = ctx->index_count;
        const ECMIndexEntry *entry;
        uint64_t relative, unit, physical;
        size_t within, count;

        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (ctx->index[mid].logical_offset <= offset)
                lo = mid + 1;
            else
                hi = mid;
        }

        if (lo == 0)
            return -1;
        entry = &ctx->index[lo - 1];
        relative = offset - entry->logical_offset;
        if (relative >= entry->output_size ||
            entry->output_unit_size == 0)
            return -1;

        unit = relative / entry->output_unit_size;
        within = (size_t)(relative % entry->output_unit_size);
        if (unit >= entry->unit_count)
            return -1;

        /*
         * Type 0 is a contiguous literal record. Read up to its
         * remaining length in one operation, rather than byte by byte.
         * Encoded sector types must still respect unit boundaries.
         */
        if (entry->type == 0)
            count = (size_t)(entry->output_size - relative);
        else
            count = entry->output_unit_size - within;

        if (count > length)
            count = length;

        if (entry->type == 0) {
            physical = entry->physical_offset + relative;
            if (physical > INT64_MAX ||
                ecm_file_seek(f, (int64_t)physical, SEEK_SET) != 0 ||
                fread(out, 1, count, f) != count)
                return -1;
        }
        else {
            physical = entry->physical_offset +
                       unit * entry->input_unit_size;
            if (physical > INT64_MAX ||
                ecm_file_seek(f, (int64_t)physical, SEEK_SET) != 0 ||
                ecm_read_unit(f, entry->type, buffer, TRUE) != 0)
                return -1;

            memcpy(out, buffer +
                   ((entry->type == 2 || entry->type == 3) ? 0x10 : 0) +
                   within, count);
        }

        out += count;
        offset += count;
        length -= count;
    }

    return 0;
}

static int handleecm_ctx(const char *isoname, FILE *cdh,
                         ECMContext *ctx, s32 *accurate_length)
{
	size_t name_len;
	u8 header[4];
	u8 tbuf1[CD_FRAMESIZE_RAW];

	if (isoname == NULL || cdh == NULL || ctx == NULL)
		return -1;

	if (ctx->detected)
		return -1;

	name_len = strlen(isoname);
	if (name_len < 4 || strcmp(isoname + name_len - 4, ".ecm") != 0)
		return -1;

	if (fseek(cdh, 0, SEEK_SET) != 0)
		return -1;

	if (fread(header, 1, sizeof(header), cdh) != sizeof(header) ||
	    header[0] != 'E' || header[1] != 'C' ||
	    header[2] != 'M' || header[3] != 0)
		return -1;

	ctx->read_func_o = cdread_normal;
	ctx->decoded_sectors = 0;
	ctx->len_decoded_buffer = 0;
	ctx->sector_count = 0;
	ecm_index_destroy(ctx);
	memset(&ctx->decoded_cache, 0, sizeof(ctx->decoded_cache));

	eccedc_init();

	/* The record index replaces the sizing pass. The existing second pass
	 * still reconstructs sectors, verifies the checksum and fills the cache.
	 */
	ctx->detected = TRUE;

	if (ecm_build_index(cdh, ctx) != 0)
		goto error;

	{
		u32 expected_ecm_sectors = ctx->sector_count;

		if (expected_ecm_sectors == 0 ||
		    expected_ecm_sectors > UINT32_MAX / CD_FRAMESIZE_RAW ||
		    expected_ecm_sectors > INT_MAX)
			goto error;

		ctx->len_decoded_buffer =
			expected_ecm_sectors * CD_FRAMESIZE_RAW;

		/* A complete seekable cache is required for safe random reads. */
		if (ecm_cache_create(&ctx->decoded_cache, ctx->len_decoded_buffer) != 0)
			goto error;

		ctx->decoded_sectors = 1;

		if (cdread_ecm_decode_ctx(ctx, cdh, 0U, tbuf1, INT_MAX) != 0 ||
		    ctx->decoded_sectors != expected_ecm_sectors ||
		    ctx->sector_count != expected_ecm_sectors ||
		    ctx->len_decoded_buffer !=
		        expected_ecm_sectors * CD_FRAMESIZE_RAW ||
		    ctx->decoded_cache.size != ctx->len_decoded_buffer ||
		    ctx->decoded_cache.position != ctx->len_decoded_buffer)
			goto error;
	}


    /*
     * Temporary opt-in audit: compare indexed output against the fully
     * decoded, checksum-verified cache. Restore both file positions.
     */
    if (getenv("PCSXR_ECM_COMPARE") != NULL) {
        u8 indexed[65536], reference[65536];
        uint64_t offset = 0;
        size_t saved = ctx->decoded_cache.position;
        int64_t file_pos = ecm_file_tell(cdh);
        int ok = file_pos >= 0;

        while (ok && offset < ctx->logical_size) {
            size_t n = sizeof(indexed);
            if (n > ctx->logical_size - offset)
                n = (size_t)(ctx->logical_size - offset);

            if (ecm_index_read_range(ctx, cdh, offset, indexed, n) != 0 ||
                ecm_cache_seek(&ctx->decoded_cache, (size_t)offset) != 0 ||
                ecm_cache_read(&ctx->decoded_cache, reference, n) != 0) {
                fprintf(stderr, "ECM INDEX COMPARE: read error at %llu\n",
                        (unsigned long long)offset);
                ok = 0;
                break;
            }

            if (memcmp(indexed, reference, n) != 0) {
                size_t i = 0;
                while (i < n && indexed[i] == reference[i])
                    i++;
                fprintf(stderr,
                        "ECM INDEX COMPARE: mismatch at %llu (%02x != %02x)\n",
                        (unsigned long long)(offset + i),
                        indexed[i], reference[i]);
                ok = 0;
                break;
            }
            offset += n;
        }

        /* Check nonsequential reads, including sector boundaries. */
        if (ok && ctx->logical_size >= sizeof(indexed)) {
            unsigned int i;
            uint32_t state = 0x12345678U;
            uint64_t limit = ctx->logical_size - sizeof(indexed);

            for (i = 0; i < 128; i++) {
                size_t n = 1 + (i * 509U) % sizeof(indexed);
                uint64_t pos;

                state = state * 1664525U + 1013904223U;
                pos = state % (limit + 1);
                if (i == 0)
                    pos = 0;
                else if (i == 1)
                    pos = limit;

                if (ecm_index_read_range(ctx, cdh, pos, indexed, n) != 0 ||
                    ecm_cache_seek(&ctx->decoded_cache, (size_t)pos) != 0 ||
                    ecm_cache_read(&ctx->decoded_cache, reference, n) != 0 ||
                    memcmp(indexed, reference, n) != 0) {
                    fprintf(stderr, "ECM INDEX RANDOM: FAIL at %llu\\n",
                            (unsigned long long)pos);
                    ok = 0;
                    break;
                }
            }
            if (ok)
                fprintf(stderr, "ECM INDEX RANDOM: PASS (128 reads)\\n");
        }

        if (ecm_cache_seek(&ctx->decoded_cache, saved) != 0 ||
            file_pos < 0 || ecm_file_seek(cdh, file_pos, SEEK_SET) != 0)
            ok = 0;

        fprintf(stderr, "ECM INDEX COMPARE: %s (%llu bytes)\n",
                ok ? "PASS" : "FAIL", (unsigned long long)offset);
    }

	if (accurate_length)
		*accurate_length = (s32)ctx->sector_count;

	SysPrintf(_("\nDetected ECM file with proper header and filename suffix.\n"));
	return 0;

error:
	ecm_cache_destroy(&ctx->decoded_cache);
	ecm_index_destroy(ctx);
	ctx->decoded_sectors = 0;
	ctx->len_decoded_buffer = 0;
	ctx->sector_count = 0;
	ctx->detected = FALSE;
	ctx->read_func_o = NULL;
	return -1;
}

/*
 * Standalone and archive-backed ECMs share the same contextual decoder.
 * Other physical files (for example audio tracks) retain normal reading.
 */
static int cdread_ecm_decode_standalone(FILE *f, unsigned int base,
                                        void *dest, int sector)
{
    if (f != standalone_ecm_file)
        return cdread_normal(f, base, dest, sector);

    return cdread_ecm_decode_ctx(&standalone_ecm_context,
                                 f, base, dest, sector);
}

/* Release only the standalone/archive context; CUE contexts are refcounted. */
static void ecm_reset_context(ECMContext *ctx)
{
    if (ctx == NULL)
        return;

    ecm_cache_destroy(&ctx->decoded_cache);
    ecm_index_destroy(ctx);
    memset(ctx, 0, sizeof(*ctx));
}

/*
 * A standalone single-track ECM has no CUE from which to build ti[].
 * Register its decoded sectors as one DATA track so ISOgetStatus() reports
 * valid media. ISOreadTrack() still reads through cdimg_read_func because
 * no CUE file index is assigned; CUE-backed ECMs use handleecm_ctx().
 * The MSF minute field is u8, so the lead-out length must stay below
 * 256 minutes. Never overwrite a track table already built by a parser.
 */
static int ecm_register_single_data_track(void)
{
	if (numtracks != 0 ||
	    standalone_ecm_context.sector_count == 0 ||
	    standalone_ecm_context.sector_count >= 256U * 60U * 75U)
		return -1;

	memset(&ti[1], 0, sizeof(ti[1]));
	ti[1].type = DATA;
	sec2msf(2U * 75U, ti[1].start);
	sec2msf(standalone_ecm_context.sector_count, ti[1].length);
	numtracks = 1;

	return 0;
}

int handleecm(const char *isoname, FILE *cdh, s32 *accurate_length)
{
    if (isoname == NULL || cdh == NULL)
        return -1;

    if (!standalone_ecm_context.detected) {
        if (standalone_ecm_file != NULL)
            return -1;

        if (handleecm_ctx(isoname, cdh,
                          &standalone_ecm_context,
                          accurate_length) != 0)
            return -1;

        standalone_ecm_file = cdh;
    }
    else if (standalone_ecm_file != cdh) {
        return -1;
    }

    /*
     * A parser-created CUE track table is authoritative. Only a plain
     * standalone image needs a synthetic single DATA track.
     */
    if (numtracks == 0 && ecm_register_single_data_track() != 0) {
        ecm_reset_context(&standalone_ecm_context);
        standalone_ecm_file = NULL;
        return -1;
    }

    if (accurate_length)
        *accurate_length = (s32)standalone_ecm_context.sector_count;

    cdimg_read_func = cdread_ecm_decode_standalone;
    return 0;
}

int (*cdimg_read_func_archive)(FILE *f, unsigned int base, void *dest, int sector) = NULL;
#ifdef HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>

struct archive *a = NULL;
u32 len_uncompressed_buffer = 0;
void *cdimage_buffer_mem = NULL;
FILE* cdimage_buffer = NULL; //cdHandle to store file
static uint64_t archive_data_end = 0;

int aropen(FILE* fparchive, const char* _fn) {
	struct archive *scan = NULL;
	struct archive_entry *entry = NULL;
	uint64_t entry_index = 0;
	uint64_t selected_index = UINT64_MAX;
	uint64_t selected_size = 0;
	la_int64_t entry_size;
	int r;

	(void)fparchive;

	if (a == NULL && cdimage_buffer == NULL) {
		archive_entry_size_bytes = 0;
		len_uncompressed_buffer = 0;
		archive_data_end = 0;
		archive_read_failed = FALSE;

		/* First pass: find the largest regular file by entry index. */
		scan = archive_read_new();
		if (scan == NULL)
			return -1;

		if (archive_read_support_compression_all(scan) != ARCHIVE_OK ||
		    archive_read_support_format_all(scan) != ARCHIVE_OK) {
			SysPrintf("Archive: cannot initialize reader.\n");
			archive_read_free(scan);
			return -1;
		}

		r = archive_read_open_filename(scan, _fn,
					       75 * CD_FRAMESIZE_RAW);
		if (r != ARCHIVE_OK) {
			SysPrintf("Archive open failed (%i).\n", r);
			archive_read_free(scan);
			return -1;
		}

		while ((r = archive_read_next_header(scan, &entry)) == ARCHIVE_OK) {
			entry_size = archive_entry_size(entry);

			if (archive_entry_filetype(entry) == AE_IFREG &&
			    entry_size > 0 &&
			    (uint64_t)entry_size > selected_size) {
				selected_size = (uint64_t)entry_size;
				selected_index = entry_index;
			}

			entry_index++;
		}

		if (r != ARCHIVE_EOF) {
			SysPrintf("Archive entry scan failed (%i).\n", r);
			archive_read_free(scan);
			return -1;
		}

		archive_read_free(scan);
		scan = NULL;

		if (selected_index == UINT64_MAX ||
		    selected_size == 0 ||
		    selected_size > UINT_MAX) {
			SysPrintf("Archive has no usable entry or entry is too large.\n");
			return -1;
		}

		/* Second pass: reopen and advance to the selected entry. */
		a = archive_read_new();
		if (a == NULL)
			return -1;

		if (archive_read_support_compression_all(a) != ARCHIVE_OK ||
		    archive_read_support_format_all(a) != ARCHIVE_OK) {
			SysPrintf("Archive: cannot initialize extraction reader.\n");
			archive_read_free(a);
			a = NULL;
			return -1;
		}

		r = archive_read_open_filename(a, _fn,
					       75 * CD_FRAMESIZE_RAW);
		if (r != ARCHIVE_OK) {
			SysPrintf("Archive reopen failed (%i).\n", r);
			archive_read_free(a);
			a = NULL;
			return -1;
		}

		for (entry_index = 0; entry_index <= selected_index;
		     entry_index++) {
			r = archive_read_next_header(a, &entry);
			if (r != ARCHIVE_OK) {
				SysPrintf("Archive selected entry disappeared (%i).\n", r);
				archive_read_free(a);
				a = NULL;
				return -1;
			}
		}

		entry_size = archive_entry_size(entry);
		if (archive_entry_filetype(entry) != AE_IFREG ||
		    entry_size <= 0 ||
		    (uint64_t)entry_size != selected_size) {
			SysPrintf("Archive selected entry changed between reads.\n");
			archive_read_free(a);
			a = NULL;
			return -1;
		}

		len_uncompressed_buffer = (u32)selected_size;
		archive_entry_size_bytes = selected_size;
		SysPrintf(" -- Selected entry %s (%u bytes)",
			  archive_entry_pathname(entry),
			  len_uncompressed_buffer);
	}

	if (cdimage_buffer == NULL || cdHandle != cdimage_buffer) {
		if (cdimage_buffer_mem == NULL) {
			/* The current implementation uses an in-memory image. */
			cdimage_buffer_mem = calloc(1, len_uncompressed_buffer);
			if (cdimage_buffer_mem == NULL) {
				SysMessage("Could not reserve memory for archive image.\n");
				if (a != NULL) {
					archive_read_free(a);
					a = NULL;
				}
				archive_entry_size_bytes = 0;
				len_uncompressed_buffer = 0;
				return -1;
			}
		}

		if (FALSE) {
			cdimage_buffer = fopen("/tmp/pcsxr.tmp.bin", "w+b");
		} else {
			cdimage_buffer = fmemopen(cdimage_buffer_mem,
						  len_uncompressed_buffer, "w+b");
		}

		if (cdimage_buffer == NULL) {
			SysMessage("Could not create archive image buffer.\n");
			free(cdimage_buffer_mem);
			cdimage_buffer_mem = NULL;
			if (a != NULL) {
				archive_read_free(a);
				a = NULL;
			}
			archive_entry_size_bytes = 0;
			len_uncompressed_buffer = 0;
			return -1;
		}
	}

	if (cdHandle != cdimage_buffer) {
		if (cdHandle != NULL)
			fclose(cdHandle);
		cdHandle = cdimage_buffer;
	}

	return 0;
}

/*
 * Extract archive blocks until the requested logical byte position is
 * available. Keeping this operation independent of sector decoding lets
 * ECM inspect the complete compressed file before its two decoding passes.
 * Block offsets are logical archive offsets; sparse gaps remain zero-filled
 * in the calloc-backed image buffer.
 */
static int archive_extract_until(uint64_t readsize)
{
	la_int64_t block_offset;
	size_t size;
	const void *buff;
	int r;

	if (archive_read_failed || cdimage_buffer == NULL)
		return -1;

	if (readsize > len_uncompressed_buffer)
		readsize = len_uncompressed_buffer;

	while (archive_data_end < readsize && a != NULL) {
		r = archive_read_data_block(a, &buff, &size, &block_offset);

		if (r == ARCHIVE_EOF) {
			/* EOF also establishes that the remaining sparse area is empty. */
			archive_data_end = len_uncompressed_buffer;
			archive_read_free(a);
			a = NULL;
			break;
		}

		if (r != ARCHIVE_OK || block_offset < 0 ||
		    (uint64_t)block_offset > len_uncompressed_buffer ||
		    size > len_uncompressed_buffer - (uint64_t)block_offset) {
			SysPrintf("Archive: invalid or failed data block.\n");
			archive_read_failed = TRUE;
			archive_read_free(a);
			a = NULL;
			return -1;
		}

		if (fseek(cdimage_buffer, (long)block_offset, SEEK_SET) != 0 ||
		    (size != 0 && fwrite(buff, 1, size, cdimage_buffer) != size)) {
			SysPrintf("Archive: failed to write extracted data.\n");
			archive_read_failed = TRUE;
			archive_read_free(a);
			a = NULL;
			return -1;
		}

		if ((uint64_t)block_offset + size > archive_data_end)
			archive_data_end = (uint64_t)block_offset + size;
	}

	if (archive_data_end < readsize) {
		SysPrintf("Archive: requested data is not fully available.\n");
		archive_read_failed = TRUE;
		return -1;
	}

	if (fflush(cdimage_buffer) != 0) {
		archive_read_failed = TRUE;
		return -1;
	}

	return 0;
}

static int cdread_archive(FILE *f, unsigned int base, void *dest, int sector)
{
	uint64_t bytes_per_sector;
	uint64_t readsize;

	/* Other tracks, such as separate CDDA files, use their own reader. */
	if (f != cdHandle) {
		if (cdimg_read_func_archive == NULL)
			return -1;
		return cdimg_read_func_archive(f, base, dest, sector);
	}

	if (archive_read_failed || cdimage_buffer == NULL ||
	    cdimg_read_func_archive == NULL || sector < 0)
		return -1;

	if (a != NULL) {
		if (cdimg_read_func_archive == cdread_2048)
			bytes_per_sector = 2048U;
		else if (cdimg_read_func_archive == cdread_normal)
			bytes_per_sector = CD_FRAMESIZE_RAW;
		else if (cdimg_read_func_archive == cdread_sub_mixed)
			bytes_per_sector = CD_FRAMESIZE_RAW + SUB_FRAMESIZE;
		else
			/* Compressed formats have no direct sector-to-byte mapping. */
			bytes_per_sector = 0;

		if (bytes_per_sector == 0)
			readsize = len_uncompressed_buffer;
		else
			readsize = (uint64_t)base +
				((uint64_t)sector + 1) * bytes_per_sector;

		if (archive_extract_until(readsize) < 0)
			return -1;
	}

	return cdimg_read_func_archive(cdimage_buffer, base, dest, sector);
}
int handlearchive(const char *isoname, s32* accurate_length)
{
	char signature[4];
	int ret = -1;

	if ((ret = aropen(cdHandle, isoname)) == 0) {
		cdimg_read_func = cdread_archive;
		SysPrintf("[+archive]");

		if (!standalone_ecm_context.detected) {
			/* Only four bytes are needed to identify the image.
			 * Avoid extracting an arbitrary number of sectors.
			 */
			cdimg_read_func_archive = cdread_normal;
			if (len_uncompressed_buffer < sizeof(signature) ||
			    archive_extract_until(sizeof(signature)) < 0) {
				SysPrintf("Archive: failed to extract image signature.\n");
				return -2;
			}

			/*
			 * ECM needs random access to the complete compressed stream for
			 * both decoder passes. Finish extraction before opening it.
			 */
			if (fseek(cdimage_buffer, 0, SEEK_SET) != 0 ||
			    fread(signature, 1, sizeof(signature), cdimage_buffer) !=
			    sizeof(signature)) {
				SysPrintf("Archive: failed to read image signature.\n");
				return -2;
			}

			if (memcmp(signature, "ECM\0", sizeof(signature)) == 0) {
				if (archive_extract_until(len_uncompressed_buffer) < 0 ||
				    fseek(cdimage_buffer, 0, SEEK_SET) != 0) {
					SysPrintf("Archive: failed to extract complete ECM image.\n");
					return -2;
				}

				/*
				 * Once the ECM signature is recognized, decoding failure is
				 * fatal: never expose compressed ECM bytes as raw CD sectors.
				 */
				if (handleecm("test.ecm", cdimage_buffer, accurate_length) != 0) {
					SysPrintf("Archive: ECM image could not be decoded.\n");
					return -2;
				}

				cdimg_read_func_archive = cdread_ecm_decode_standalone;
				cdimg_read_func = cdread_archive;
				SysPrintf("[+ecm]");
			} else if (fseek(cdimage_buffer, 0, SEEK_SET) != 0) {
				SysPrintf("Archive: failed to rewind extracted image.\n");
				return -2;
			}
		} else {
			SysPrintf("[+ecm]");
		}
	}

	return ret;
}
#else
int aropen(FILE* fparchive, const char* _fn) {return -1;}
static int cdread_archive(FILE *f, unsigned int base, void *dest, int sector) {return -1;}
int handlearchive(const char *isoname, s32* accurate_length) {return -1;}
#endif

static unsigned char * CALLBACK ISOgetBuffer_compr(void) {
	return compr_img->buff_raw[compr_img->sector_in_blk] + 12;
}

static unsigned char * CALLBACK ISOgetBuffer(void) {
	return cdbuffer + 12;
}

static void PrintTracks(void) {
	int i;

	for (i = 1; i <= numtracks; i++) {
		SysPrintf(_("Track %.2d (%s) - Start %.2d:%.2d:%.2d, Length %.2d:%.2d:%.2d\n"),
			i, (ti[i].type == DATA ? "DATA" : ti[i].cddatype == CCDDA ? "CZDA" : "CDDA"),
			ti[i].start[0], ti[i].start[1], ti[i].start[2],
			ti[i].length[0], ti[i].length[1], ti[i].length[2]);
	}
}

// This function is invoked by the front-end when opening an ISO
// file for playback
static long CALLBACK ISOopen(void) {
	int is_chd = FALSE;
	int cue_ret;
	int archive_ret;
	int cue_data_sector_size = 0;
	int i;
	char signature[8];

	if (cdHandle != NULL) {
		return 0; // it's already open
	}

	cdHandle = fopen(GetIsoFile(), "rb");
	if (cdHandle == NULL) {
		return -1;
	}

	SysPrintf(_("Loaded CD Image: %s"), GetIsoFile());

	cddaBigEndian = FALSE;
	subChanMixed = FALSE;
	subChanRaw = FALSE;
	subChanMissing = FALSE;
	memset(subbuffer, 0, sizeof(subbuffer));
	pregapOffset = 0;
	cdrIsoMultidiskCount = 1;
	multifile = FALSE;
	isMode1ISO = FALSE;

	CDR_getBuffer = ISOgetBuffer;
	cdimg_read_func = cdread_normal;
	cdimg_read_func_archive = NULL;

	/* Detect CHD by its file signature without disturbing other formats. */
	if (fread(signature, 1, sizeof(signature), cdHandle) == sizeof(signature) &&
	    memcmp(signature, "MComprHD", sizeof(signature)) == 0) {
		if (fseek(cdHandle, 0, SEEK_SET) != 0 ||
		    chd_open_image() != 0) {
			fclose(cdHandle);
			cdHandle = NULL;
			return -1;
		}
		is_chd = TRUE;
		SysPrintf("[+chd]");
	}
	else {
		fseek(cdHandle, 0, SEEK_SET);
	}

	cue_ret = is_chd ? -1 : parsecue(GetIsoFile());
	if (cue_ret == -2) {
		ISOclose();
		return -1;
	}
	if (cue_ret == 0) {
		SysPrintf("[+cue]");
	}
	else if (!is_chd && parsetoc(GetIsoFile()) == 0) {
		SysPrintf("[+toc]");
	}
	else if (!is_chd && parseccd(GetIsoFile()) == 0) {
		SysPrintf("[+ccd]");
	}
	else if (!is_chd && parsemds(GetIsoFile()) == 0) {
		SysPrintf("[+mds]");
	}
	// TODO Is it possible that cue/ccd+ecm? otherwise use else if below to supressn extra checks
	if (!is_chd && handlepbp(GetIsoFile()) == 0) {
		SysPrintf("[pbp]");
		CDR_getBuffer = ISOgetBuffer_compr;
		cdimg_read_func = cdread_compressed;
	}
	else if (!is_chd && handlecbin(GetIsoFile()) == 0) {
		SysPrintf("[cbin]");
		CDR_getBuffer = ISOgetBuffer_compr;
		cdimg_read_func = cdread_compressed;
	}
	else if (!is_chd && is_ecm_filename(GetIsoFile())) {
		/* An explicitly named ECM must decode successfully. Never
		 * reinterpret a failed ECM as an archive or raw CD image.
		 */
		if (handleecm(GetIsoFile(), cdHandle, NULL) != 0) {
			SysPrintf("ECM: failed to decode image.\n");
			ISOclose();
			return -1;
		}
		SysPrintf("[+ecm]");
	}
	else if (!is_chd) {
		archive_ret = handlearchive(GetIsoFile(), NULL);
		if (archive_ret == -2) {
			ISOclose();
			return -1;
		}
	}

	if (!is_chd && !subChanMixed && opensubfile(GetIsoFile()) == 0) {
		SysPrintf("[+sub]");
	}
	if (opensbifile(GetIsoFile()) == 0) {
		SysPrintf("[+sbi]");
	}

	if (cue_ret == 0) {
		/* A valid CUE is authoritative about DATA sector sizes. */
		for (i = 1; i <= numtracks; i++) {
			if (ti[i].type != DATA)
				continue;

			if (ti[i].cue_sector_size != 2048 &&
			    ti[i].cue_sector_size != CD_FRAMESIZE_RAW) {
				SysPrintf(".cue: unsupported DATA sector size\n");
				ISOclose();
				return -1;
			}

			if (cue_data_sector_size == 0)
				cue_data_sector_size = ti[i].cue_sector_size;
			else if (cue_data_sector_size != (int)ti[i].cue_sector_size) {
				SysPrintf(".cue: mixed DATA sector sizes are not supported\n");
				ISOclose();
				return -1;
			}
		}

		isMode1ISO = (cue_data_sector_size == 2048);
	}
	else if (!is_chd && !standalone_ecm_context.detected) {
		// guess whether it is mode1/2048
		fseek(cdHandle, 0, SEEK_END);
		if (ftell(cdHandle) % 2048 == 0) {
			unsigned int modeTest = 0;
			fseek(cdHandle, 0, SEEK_SET);
			fread(&modeTest, 4, 1, cdHandle);
			if (SWAP32(modeTest) != 0xffffff00) {
				SysPrintf("[2048]");
				isMode1ISO = TRUE;
			}
		}
		fseek(cdHandle, 0, SEEK_SET);
	}

	SysPrintf(".\n");

	PrintTracks();

	if (subChanMixed && (cdimg_read_func == cdread_normal))
		cdimg_read_func = cdread_sub_mixed;
	else if (isMode1ISO && (cdimg_read_func == cdread_normal))
		cdimg_read_func = cdread_2048;
		else if (isMode1ISO && (cdimg_read_func_archive == cdread_normal))
		cdimg_read_func_archive = cdread_2048;

	// make sure we have another handle open for cdda
	if (!is_chd && numtracks > 1 && ti[1].handle == NULL) {
		ti[1].handle = fopen(GetIsoFile(), "rb");
		if (ti[1].handle == NULL) {
			SysPrintf("Failed to open CDDA handle: %s\n", GetIsoFile());
			ISOclose();
			return -1;
		}
	}

	return 0;
}

static long CALLBACK ISOclose(void) {

	/* Close CHD before its underlying FILE handle. */
	if (chdHandle != NULL) {
		chd_close(chdHandle);
		chdHandle = NULL;
	}
	free(chdHunkBuffer);
	chdHunkBuffer = NULL;
	chdHeader = NULL;
	chdCachedHunk = UINT32_MAX;
	chdActive = FALSE;
	chdLeadout = 0;

	if (cdHandle != NULL) {
		fclose(cdHandle);
#ifdef HAVE_LIBARCHIVE
		if (cdHandle == cdimage_buffer)
			cdimage_buffer = NULL;
#endif
		cdHandle = NULL;
	}

#ifdef HAVE_LIBARCHIVE
	if (cdimage_buffer != NULL) {
		fclose(cdimage_buffer);
		cdimage_buffer = NULL;
	}
	free(cdimage_buffer_mem);
	cdimage_buffer_mem = NULL;
	if (a != NULL) {
		archive_read_free(a);
		a = NULL;
	}
	archive_data_end = 0;
	archive_read_failed = FALSE;
	archive_entry_size_bytes = 0;
	len_uncompressed_buffer = 0;
#endif
	if (subHandle != NULL) {
		fclose(subHandle);
		subHandle = NULL;
	}

	if (compr_img != NULL) {
		free(compr_img->index_table);
		free(compr_img);
		compr_img = NULL;
	}

	clear_track_table();

	subChanMixed = FALSE;
	subChanRaw = FALSE;
	subChanMissing = FALSE;
	memset(subbuffer, 0, sizeof(subbuffer));

	memset(cdbuffer, 0, sizeof(cdbuffer));
	CDR_getBuffer = ISOgetBuffer;
	cdimg_read_func = cdread_normal;
	cdimg_read_func_archive = NULL;

	/* CUE contexts were released by clear_track_table(). */
	ecm_reset_context(&standalone_ecm_context);
	standalone_ecm_file = NULL;

	return 0;
}

long CALLBACK ISOinit(void) {
	assert(cdHandle == NULL);
	assert(chdHandle == NULL);
	assert(chdHunkBuffer == NULL);
	assert(chdActive == FALSE);
	assert(subHandle == NULL);
	assert(standalone_ecm_context.detected == FALSE);
	assert(standalone_ecm_context.decoded_cache.file == NULL);
	assert(standalone_ecm_context.decoded_cache.blocks == NULL);
	assert(standalone_ecm_file == NULL);

	return 0; // do nothing
}

static long CALLBACK ISOshutdown(void) {
	ISOclose();
	return 0;
}

// return Starting and Ending Track
// buffer:
//  byte 0 - start track
//  byte 1 - end track
static long CALLBACK ISOgetTN(unsigned char *buffer) {
	buffer[0] = 1;

	if (numtracks > 0) {
		buffer[1] = numtracks;
	}
	else {
		buffer[1] = 1;
	}

	return 0;
}

// return Track Time
// buffer:
//  byte 0 - frame
//  byte 1 - second
//  byte 2 - minute
static long CALLBACK ISOgetTD(unsigned char track, unsigned char *buffer) {
	if (track == 0) {
		unsigned int sect;
		unsigned char time[3];
		if (chdActive)
			sect = (unsigned int)(chdLeadout + 150);
		else if (numtracks > 0)
			sect = msf2sec(ti[numtracks].start) + msf2sec(ti[numtracks].length);
		else
			sect = 2 * 75;
		sec2msf(sect, (char *)time);
		buffer[2] = time[0];
		buffer[1] = time[1];
		buffer[0] = time[2];
	}
	else if (numtracks > 0 && track <= numtracks) {
		buffer[2] = ti[track].start[0];
		buffer[1] = ti[track].start[1];
		buffer[0] = ti[track].start[2];
	}
	else {
		buffer[2] = 0;
		buffer[1] = 2;
		buffer[0] = 0;
	}

	return 0;
}

// decode 'raw' subchannel data ripped by cdrdao
static void DecodeRawSubData(void) {
	unsigned char subQData[12];
	int i;

	memset(subQData, 0, sizeof(subQData));

	for (i = 0; i < 8 * 12; i++) {
		if (subbuffer[i] & (1 << 6)) { // only subchannel Q is needed
			subQData[i >> 3] |= (1 << (7 - (i & 7)));
		}
	}

	memcpy(&subbuffer[12], subQData, 12);
}

// read track
// time: byte 0 - minute; byte 1 - second; byte 2 - frame
// uses bcd format
static long CALLBACK ISOreadTrack(unsigned char *time) {
	int sector = MSF2SECT(btoi(time[0]), btoi(time[1]), btoi(time[2]));
	int logical_sector;
	int track = 0, file, read_sector;
	unsigned int track_start, read_base = 0;
	FILE *read_handle = cdHandle;
	long ret;
	uint64_t chd_frame = 0;
	int chd_subcode_type = CD_SUB_NONE;
	int chd_track_index = 0;
	int chd_map;

	if (cdHandle == NULL) {
		goto read_error;
	}

	if (chdActive) {
		memset(cdbuffer, 0, sizeof(cdbuffer));
		memset(subbuffer, 0, sizeof(subbuffer));
		subChanMissing = TRUE;
		subChanRaw = FALSE;

		chd_map = chd_map_sector((uint64_t)(sector + 150), &chd_frame,
		                         &chd_subcode_type, &chd_track_index);

		if (chd_map < 0)
			goto read_error;

		if (chd_map > 0) {
			memset(cdbuffer, 0, sizeof(cdbuffer));
			memset(subbuffer, 0, sizeof(subbuffer));
			subChanMissing = TRUE;
			subChanRaw = FALSE;
			return 0;
		}

		ret = chd_read_frame(chd_frame, cdbuffer);
		if (ret != CD_FRAMESIZE_RAW)
			goto read_error;

		/*
		 * CHD CD_SUB_RAW (RW_RAW) stores bit-interleaved subcode.
		 * Extract Q into subbuffer[12..23], as expected by PCSXR.
		 * CD_SUB_NORMAL (RW) is already in the normal subcode layout.
		 */
		if (chd_subcode_type == CD_SUB_RAW)
			DecodeRawSubData();
		else if (chd_subcode_type == CD_SUB_NONE)
			memset(subbuffer, 0, sizeof(subbuffer));

		subChanRaw = FALSE;
		subChanMissing = (chd_subcode_type == CD_SUB_NONE);

		return 0;
	}

	logical_sector = sector;
	subChanMissing = FALSE;

	if (pregapOffset) {
		if (sector >= pregapOffset) {
			sector -= 2 * 75;
			if (sector < pregapOffset)
				subChanMissing = TRUE;
		}
	}

	read_sector = sector;

	if (multifile || ti[1].cue_file_index != 0) {
		boolean stored_pregap = FALSE;

		/*
		 * Select CUE tracks for both single-FILE and multi-FILE images.
		 * CUE LBAs already exclude the 150-sector MSF lead-in bias.
		 */
		for (track = numtracks; track > 1; track--) {
			if (ti[track].cue_index00_valid &&
			    logical_sector >= (int)ti[track].cue_index00_lba &&
			    logical_sector < (int)ti[track].cue_index01_lba) {
				stored_pregap = TRUE;
				break;
			}

			if (ti[track].cue_index01_valid &&
			    logical_sector >= (int)ti[track].cue_index01_lba)
				break;
		}

		if (stored_pregap) {
			track_start = ti[track].cue_index00_lba;
			read_base = ti[track].cue_index00_offset;
		}
		else {
			if (!ti[track].cue_index01_valid)
				goto read_error;

			track_start = ti[track].cue_index01_lba;
			read_base = ti[track].cue_index01_offset;
		}

		if (logical_sector < (int)track_start)
			goto read_error;

		read_sector = logical_sector - (int)track_start;

		/* Find the FILE handle associated with this track. */
		for (file = track; file > 1; file--) {
			if (ti[file].handle != NULL)
				break;
		}

		if (ti[file].handle == NULL)
			goto read_error;

		/* Keep the primary handle for the first FILE. */
		read_handle = file == 1 ? cdHandle : ti[file].handle;
	}

	if (track > 0 && ti[track].ecm != NULL) {
		uint64_t ecm_sector;
		unsigned int cue_sector_size = ti[track].cue_sector_size;

		/* ECM sectors are absolute within the decoded physical FILE. */
		if (cue_sector_size == 0 ||
		    read_base % cue_sector_size != 0 || read_sector < 0)
			goto read_error;

		ecm_sector = (uint64_t)(read_base / cue_sector_size) +
			(uint64_t)read_sector;
		if (ecm_sector > INT_MAX)
			goto read_error;

		ret = cdread_ecm_decode_ctx(ti[track].ecm, read_handle, 0U,
					    cdbuffer, (int)ecm_sector);
	}
	else {
		ret = cdimg_read_func(read_handle, read_base, cdbuffer, read_sector);
	}
	if (ret < 0)
		goto read_error;

	if (multifile && cdimg_read_func == cdread_2048) {
		memset(cdbuffer, 0, 12 * 2);
		sec2msf(logical_sector + 2 * 75, (char *)&cdbuffer[12]);
		cdbuffer[12 + 3] = 1;
	}

	if (subHandle != NULL && !subChanMissing) {
		if (fseek(subHandle, sector * SUB_FRAMESIZE, SEEK_SET) != 0)
			goto read_error;

		if (fread(subbuffer, 1, SUB_FRAMESIZE, subHandle) != SUB_FRAMESIZE)
			goto read_error;

		if (subChanRaw) DecodeRawSubData();
	}

	return 0;

read_error:
	memset(cdbuffer, 0, sizeof(cdbuffer));
	memset(subbuffer, 0, sizeof(subbuffer));
	subChanMissing = TRUE;
	return -1;
}

// plays cdda audio
// sector: byte 0 - minute; byte 1 - second; byte 2 - frame
// does NOT uses bcd format
static long CALLBACK ISOplay(unsigned char *time) {
	playing = TRUE;
	return 0;
}

// stops cdda audio
static long CALLBACK ISOstop(void) {
	playing = FALSE;
	return 0;
}

// gets subchannel data
static unsigned char* CALLBACK ISOgetBufferSub(void) {
	if ((subHandle != NULL || subChanMixed) && !subChanMissing) {
		return subbuffer;
	}

	return NULL;
}

static long CALLBACK ISOgetStatus(struct CdrStat *stat) {
	u32 sect;

	CDR__getStatus(stat);

	if (playing) {
		stat->Type = 0x02;
		stat->Status |= 0x80;
	}
	else {
		// BIOS - boot ID (CD type)
		stat->Type = (numtracks > 0) ? ti[1].type : 0;
	}

	// relative -> absolute time
	sect = cddaCurPos;
	sec2msf(sect, (u8 *)stat->Time);

	return 0;
}

// read CDDA sector into buffer
long CALLBACK ISOreadCDDA(unsigned char m, unsigned char s, unsigned char f, unsigned char *buffer) {
	unsigned char msf[3] = {m, s, f};
	unsigned int file, track, track_start = 0;
	unsigned int read_base = 0;
	boolean stored_pregap = FALSE;
	uint64_t chd_frame = 0;
	int chd_subcode_type = CD_SUB_NONE;
	int chd_track_index = 0;
	int chd_map = -1;
	int ret;

	cddaCurPos = msf2sec(msf);

	if (chdActive) {
		if (numtracks < 1) {
			memset(buffer, 0, CD_FRAMESIZE_RAW);
			return -1;
		}

		chd_map = chd_map_sector(cddaCurPos, &chd_frame,
		                         &chd_subcode_type, &chd_track_index);

		if (chd_map < 0) {
			memset(buffer, 0, CD_FRAMESIZE_RAW);
			return -1;
		}

		/* Virtual pregap/postgap sectors contain no stored audio. */
		if (chd_map > 0) {
			memset(buffer, 0, CD_FRAMESIZE_RAW);
			return 0;
		}

		if (chd_track_index < 1 || chd_track_index > numtracks ||
		    ti[chd_track_index].type != CDDA ||
		    Config.Cdda == CDDA_DISABLED) {
			memset(buffer, 0, CD_FRAMESIZE_RAW);
			return 0;
		}

		ret = chd_read_frame(chd_frame, buffer);
	}
	else {
		if (numtracks < 1) {
			memset(buffer, 0, CD_FRAMESIZE_RAW);
			return 0;
		}

		// Find the current track, including a stored INDEX 00 pregap.
		for (track = numtracks; ; track--) {
			if (ti[track].cue_index00_valid &&
			    ti[track].cue_index01_valid) {
				uint64_t pregap_start =
					(uint64_t)ti[track].cue_index00_lba + 150;
				uint64_t index01_start =
					(uint64_t)ti[track].cue_index01_lba + 150;

				if ((uint64_t)cddaCurPos >= pregap_start &&
				    (uint64_t)cddaCurPos < index01_start) {
					track_start = (unsigned int)pregap_start;
					stored_pregap = TRUE;
					break;
				}
			}

			track_start = msf2sec(ti[track].start);
			if (track_start <= cddaCurPos || track == 1)
				break;
		}

		read_base = stored_pregap ?
			ti[track].cue_index00_offset : ti[track].start_offset;

		// data tracks play silent (or CDDA set to silent)
		if (ti[track].type != CDDA || Config.Cdda == CDDA_DISABLED) {
			memset(buffer, 0, CD_FRAMESIZE_RAW);
			return 0;
		}

		file = 1;
		if (multifile) {
			// find the file that contains this track
			for (file = track; file > 1; file--)
				if (ti[file].handle != NULL)
					break;
		}

		if (ti[track].ecm != NULL) {
			uint64_t ecm_sector;
			unsigned int cue_sector_size = ti[track].cue_sector_size;
			unsigned int start_offset = read_base;
			unsigned int relative_sector = cddaCurPos - track_start;

			if (ti[file].handle == NULL || cue_sector_size == 0 ||
			    start_offset % cue_sector_size != 0) {
				memset(buffer, 0, CD_FRAMESIZE_RAW);
				return -1;
			}

			ecm_sector = (uint64_t)(start_offset / cue_sector_size) +
				relative_sector;
			if (ecm_sector > INT_MAX) {
				memset(buffer, 0, CD_FRAMESIZE_RAW);
				return -1;
			}

			ret = cdread_ecm_decode_ctx(ti[track].ecm, ti[file].handle,
						     0U, buffer, (int)ecm_sector);
		}
		else {
			/* Need to decode audio track first if compressed still (lazy). */
			if (ti[file].cddatype > BIN) {
				ret = do_decode_cdda(&(ti[file]), file);
				if (ret != 0) {
					memset(buffer, 0, CD_FRAMESIZE_RAW);
					return -1;
				}
			}

			ret = cdimg_read_func(ti[file].handle, read_base,
					       buffer, cddaCurPos - track_start);
		}
	}

	if (ret != CD_FRAMESIZE_RAW) {
		memset(buffer, 0, CD_FRAMESIZE_RAW);
		return -1;
	}

	if (Config.Cdda == CDDA_ENABLED_BE || cddaBigEndian) {
		int i;
		unsigned char tmp;

		for (i = 0; i < CD_FRAMESIZE_RAW / 2; i++) {
			tmp = buffer[i * 2];
			buffer[i * 2] = buffer[i * 2 + 1];
			buffer[i * 2 + 1] = tmp;
		}
	}

	return 0;
}

void cdrIsoInit(void) {
	CDR_init = ISOinit;
	CDR_shutdown = ISOshutdown;
	CDR_open = ISOopen;
	CDR_close = ISOclose;
	CDR_getTN = ISOgetTN;
	CDR_getTD = ISOgetTD;
	CDR_readTrack = ISOreadTrack;
	CDR_getBuffer = ISOgetBuffer;
	CDR_play = ISOplay;
	CDR_stop = ISOstop;
	CDR_getBufferSub = ISOgetBufferSub;
	CDR_getStatus = ISOgetStatus;
	CDR_readCDDA = ISOreadCDDA;

	CDR_getDriveLetter = CDR__getDriveLetter;
	CDR_configure = CDR__configure;
	CDR_test = CDR__test;
	CDR_about = CDR__about;
	CDR_setfilename = CDR__setfilename;

	numtracks = 0;
}

int cdrIsoActive(void) {
	int i;

	if (cdHandle != NULL || standalone_ecm_context.detected ||
	    standalone_ecm_context.decoded_cache.file != NULL ||
	    standalone_ecm_context.decoded_cache.blocks != NULL ||
	    chdHandle != NULL || chdHunkBuffer != NULL ||
	    compr_img != NULL)
		return TRUE;

	for (i = 0; i < MAXTRACKS; i++) {
		if (ti[i].handle != NULL || ti[i].decoded_buffer != NULL ||
		    ti[i].ecm != NULL)
			return TRUE;
	}

	return FALSE;
}
