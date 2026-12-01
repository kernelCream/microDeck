// miniz as TinyDeck Writer uses it: reading zip files (.odt, .docx) and CRC-32; no deflate, no time
#pragma once
// TinyDeck: the chips' ROMs have an old miniz of their own under the same names, and the linker
// binds those names to the ROM. Its tinfl_decompressor is laid out differently, so calls from this
// newer header corrupt the heap: this copy gets names of its own.
#define tinfl_decompress td_tinfl_decompress
#define tinfl_decompress_mem_to_heap td_tinfl_decompress_mem_to_heap
#define tinfl_decompress_mem_to_mem td_tinfl_decompress_mem_to_mem
#define tinfl_decompress_mem_to_callback td_tinfl_decompress_mem_to_callback
#define tinfl_decompressor_alloc td_tinfl_decompressor_alloc
#define tinfl_decompressor_free td_tinfl_decompressor_free
#define mz_crc32 td_mz_crc32
#define mz_adler32 td_mz_adler32
#define mz_free td_mz_free
#define MINIZ_NO_DEFLATE_APIS
#define MINIZ_NO_ARCHIVE_WRITING_APIS
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz.h"
