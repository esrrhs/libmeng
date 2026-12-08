#pragma once

#include "meng.h"
#include <stdint.h>

#ifndef MMALLOC
#define MMALLOC(x) malloc(x)
#endif

#ifndef MFREE
#define MFREE(x) free(x)
#endif

#define MENG_MAGIC 0xDEADBEEF
#define MENG_FLAG_GUARD_PAGE  1u
#define MENG_FLAG_STACK_MMAP  2u
#define MENG_FLAG_STACK_VM    4u

#define MENG_CANARY_WORDS 4
#define MENG_CANARY_SIZE  (MENG_CANARY_WORDS * 8)
#define MENG_CANARY_VALUE 0xA5A5A5A5DEADBEEFULL

enum meng_status
{
	ms_start = 0,
	ms_running = 1,
	ms_end = 2,
};

struct meng
{
	meng_main func;
	int status;
	char * father_context;
	char * last_context;
	char * stack;
	size_t stacksize;
	void * arg;
	size_t argsize;
	uint32_t magic;
	uint32_t flags;
	void * stack_region;
	size_t stack_region_size;
};

// save old, load new
extern "C" void swap_context(char * old_context, char * new_context);

// ini
extern "C" void ini_context(char * context);

// get meng pointer (legacy ABI hook)
extern "C" meng * get_meng();

#if defined(_WIN32)
#if defined(__x86_64__) || defined(_M_X64)
// Windows x64 MinGW (registers: 240 bytes, TEB fields: 40 bytes, pad to 288)
#define CONTEXT_SIZE (288)
#define CONTEXT_RSP_POS (64)
#define CONTEXT_RIP_POS (72)
#define CONTEXT_RBP_POS (8)
#define CONTEXT_TEB_STACKBASE_POS (240)
#define CONTEXT_TEB_STACKLIMIT_POS (248)
#define CONTEXT_TEB_DEALLOC_POS (256)
#define CONTEXT_TEB_FIBERDATA_POS (264)
#define CONTEXT_TEB_GUARANTEED_POS (272)
#else
// Windows x86 32-bit (callee-saved + TEB fields; keep 64-byte context)
#define CONTEXT_SIZE (64)
#define CONTEXT_RSP_POS (16)
#define CONTEXT_RIP_POS (20)
#define CONTEXT_RBP_POS (4)
#define CONTEXT_TEB_STACKBASE_POS (24)
#define CONTEXT_TEB_STACKLIMIT_POS (28)
#define CONTEXT_TEB_DEALLOC_POS (32)
#define CONTEXT_TEB_FIBERDATA_POS (36)
#define CONTEXT_TEB_GUARANTEED_POS (40)
#endif
#elif defined(__x86_64__) || defined(_M_X64)
// Linux / macOS System V AMD64:
// Layout includes caller-saved GPRs and xmm0-7 for historical completeness.
// MXCSR and x87 control word are not saved/restored.
#define CONTEXT_SIZE (264)
#define CONTEXT_RIP_POS (64)
#define CONTEXT_RBP_POS (56)
#define CONTEXT_RSP_POS (48)
#elif defined(__aarch64__) || defined(_M_ARM64)
#define CONTEXT_SIZE (176)
#define CONTEXT_LR_POS (88)
#define CONTEXT_FP_POS (80)
#define CONTEXT_SP_POS (96)
#elif defined(__i386__) || defined(_M_IX86)
#define CONTEXT_SIZE (64)
#define CONTEXT_RSP_POS (16)
#define CONTEXT_RIP_POS (20)
#define CONTEXT_RBP_POS (4)
#endif
