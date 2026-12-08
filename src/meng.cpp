#include "meng.h"
#include "common.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif

#ifndef MENG_GUARD_PAGE
#define MENG_GUARD_PAGE 1
#endif

static thread_local meng * g_current_meng = nullptr;

static meng_contract_fail_fn g_contract_hook = nullptr;

#if defined(MENG_ENABLE_TEST_HOOKS)
static int g_alloc_succeed_before_fail = 0;
static int g_alloc_fail_remaining = 0;

extern "C" void meng_test_force_alloc_fail(int count)
{
	g_alloc_succeed_before_fail = 0;
	g_alloc_fail_remaining = count > 0 ? count : 0;
}

extern "C" void meng_test_force_alloc_fail_after(int succeed_count, int fail_count)
{
	g_alloc_succeed_before_fail = succeed_count > 0 ? succeed_count : 0;
	g_alloc_fail_remaining = fail_count > 0 ? fail_count : 0;
}

static int should_fail_alloc(void)
{
	if (g_alloc_succeed_before_fail > 0)
	{
		g_alloc_succeed_before_fail--;
		return 0;
	}
	if (g_alloc_fail_remaining > 0)
	{
		g_alloc_fail_remaining--;
		return 1;
	}
	return 0;
}
#else
static int should_fail_alloc(void)
{
	return 0;
}
#endif

static bool size_add(size_t a, size_t b, size_t * out)
{
	if (a > SIZE_MAX - b)
		return false;
	*out = a + b;
	return true;
}

static bool size_align_up(size_t n, size_t align, size_t * out)
{
	if (align == 0 || (align & (align - 1)) != 0)
		return false;
	size_t mask = align - 1;
	if (n > SIZE_MAX - mask)
		return false;
	*out = (n + mask) & ~mask;
	return true;
}

static size_t meng_page_size(void)
{
#if defined(_WIN32)
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	return si.dwPageSize ? (size_t)si.dwPageSize : 4096;
#else
	long p = sysconf(_SC_PAGESIZE);
	return p > 0 ? (size_t)p : 4096;
#endif
}

static void * meng_malloc(size_t n)
{
	if (should_fail_alloc())
		return nullptr;
	return MMALLOC(n);
}

static void * alloc_stack_region(size_t size, uint32_t * flags, int * hook_failed)
{
	if (hook_failed)
		*hook_failed = 0;
	if (should_fail_alloc())
	{
		if (hook_failed)
			*hook_failed = 1;
		return nullptr;
	}

#if MENG_GUARD_PAGE
#if defined(_WIN32)
	void * p = VirtualAlloc(NULL, (SIZE_T)size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if (!p)
		return nullptr;
	*flags |= MENG_FLAG_STACK_VM;
	DWORD old = 0;
	if (VirtualProtect(p, (SIZE_T)meng_page_size(), PAGE_NOACCESS, &old))
		*flags |= MENG_FLAG_GUARD_PAGE;
	return p;
#else
	void * p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
		return nullptr;
	*flags |= MENG_FLAG_STACK_MMAP;
	if (mprotect(p, meng_page_size(), PROT_NONE) == 0)
		*flags |= MENG_FLAG_GUARD_PAGE;
	return p;
#endif
#else
	(void)flags;
	return MMALLOC(size);
#endif
}

static void free_stack_region(void * p, size_t size, uint32_t flags)
{
	if (!p)
		return;
#if defined(_WIN32)
	if (flags & MENG_FLAG_STACK_VM)
	{
		VirtualFree(p, 0, MEM_RELEASE);
		return;
	}
#else
	if (flags & MENG_FLAG_STACK_MMAP)
	{
		munmap(p, size);
		return;
	}
#endif
	MFREE(p);
}

static void write_canary(char * slot)
{
	uint64_t * c = (uint64_t *)slot;
	for (int i = 0; i < MENG_CANARY_WORDS; i++)
		c[i] = MENG_CANARY_VALUE;
}

static void meng_check_canary(const meng * m)
{
	if (!m || !m->stack)
		return;
	const uint64_t * c = (const uint64_t *)(m->stack - MENG_CANARY_SIZE);
	for (int i = 0; i < MENG_CANARY_WORDS; i++)
	{
		if (c[i] != MENG_CANARY_VALUE)
		{
			fprintf(stderr, "libmeng: stack canary corrupted (possible stack overflow)\n");
			fflush(stderr);
			abort();
		}
	}
}

/* Never call CRT stdio here: on Windows this may run on a custom
 * coroutine stack (for example rejecting meng_yield of a non-current
 * handle). Debug fprintf/_chkstk can then touch the guard page and
 * kill the process. Default rejection is silent; an optional hook may
 * observe the message but must itself avoid CRT stdio on that stack. */
static void meng_contract_fail(const char * msg)
{
	meng_contract_fail_fn hook = g_contract_hook;
	if (hook)
		hook(msg);
}

MENG_API void meng_set_contract_fail_hook(meng_contract_fail_fn hook)
{
	g_contract_hook = hook;
}

static int status_load(const meng * m)
{
	return __atomic_load_n(&m->status, __ATOMIC_ACQUIRE);
}

static void status_store(meng * m, int v)
{
	__atomic_store_n(&m->status, v, __ATOMIC_RELEASE);
}

static int status_cas(meng * m, int expected, int desired)
{
	int e = expected;
	return __atomic_compare_exchange_n(&m->status, &e, desired, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

#if defined(_WIN32)
/* Raw stack switching is safer once the thread is a fiber: Windows then
 * expects TEB stack fields to move. Convert lazily, before the swap,
 * while still on the OS thread stack. Nested meng_run is already a fiber.
 * The library never calls ConvertFiberToThread; after the first successful
 * meng_run the thread stays a fiber for the rest of its life. */
static int meng_ensure_thread_is_fiber(void)
{
	if (IsThreadAFiber())
		return 1;
	return ConvertThreadToFiber(NULL) != NULL ? 1 : 0;
}
#endif

extern "C" meng * get_meng()
{
	return g_current_meng;
}

extern "C" void on_meng_main_quit()
{
	meng * p = g_current_meng;
	assert(p);
	status_store(p, ms_end);
	assert(p->magic == (uint32_t)MENG_MAGIC);
	swap_context(p->last_context, p->father_context);
}

static void meng_trampoline()
{
	meng * m = g_current_meng;
	assert(m);
	if (m->func)
	{
		/* C trampoline does not catch C++ exceptions. C entry points must
		 * not throw; the C++ wrapper (meng.hpp) catches inside its own
		 * entry_func before returning to this trampoline. */
		m->func(m, m->arg, m->argsize);
	}
	on_meng_main_quit();
}

static void setup_initial_context(meng * ret)
{
	ini_context(ret->last_context);

#if defined(_WIN32)
	#if defined(__x86_64__) || defined(_M_X64)
	// Windows x64 ABI: 16-byte aligned stack + 32-byte shadow space
	uintptr_t sp = (uintptr_t)(ret->stack + ret->stacksize);
	sp = (sp & ~0xFULL) - 40;

	*(long long *)(ret->last_context + CONTEXT_RIP_POS) = (long long)meng_trampoline;
	*(long long *)(ret->last_context + CONTEXT_RSP_POS) = (long long)sp;
	*(long long *)(ret->last_context + CONTEXT_RBP_POS) = (long long)sp;

	// Windows x64 TEB: StackBase / StackLimit / DeallocationStack /
	// FiberData / GuaranteedStackBytes. DeallocationStack is the
	// reserved-region base (the VirtualAlloc pointer), not mid-stack.
	*(uintptr_t *)(ret->last_context + CONTEXT_TEB_STACKBASE_POS) =
		(uintptr_t)(ret->stack + ret->stacksize);
	*(uintptr_t *)(ret->last_context + CONTEXT_TEB_STACKLIMIT_POS) =
		(uintptr_t)(ret->stack);
	*(uintptr_t *)(ret->last_context + CONTEXT_TEB_DEALLOC_POS) =
		(uintptr_t)(ret->stack_region ? ret->stack_region : ret->stack);
	/* FiberData is filled with GetCurrentFiber() in meng_run before
	 * the first swap so the TEB stays coherent on the host thread. */
	*(uintptr_t *)(ret->last_context + CONTEXT_TEB_FIBERDATA_POS) = 0;
	*(uintptr_t *)(ret->last_context + CONTEXT_TEB_GUARANTEED_POS) = 0;
	#else
	// Windows x86 32-bit ABI + TEB (FS offsets, not GS)
	uintptr_t sp = (uintptr_t)(ret->stack + ret->stacksize);
	sp = (sp & ~0xFULL) - 16;

	*(long *)(ret->last_context + CONTEXT_RIP_POS) = (long)meng_trampoline;
	*(long *)(ret->last_context + CONTEXT_RSP_POS) = (long)sp;
	*(long *)(ret->last_context + CONTEXT_RBP_POS) = (long)sp;

	*(uint32_t *)(ret->last_context + CONTEXT_TEB_STACKBASE_POS) =
		(uint32_t)(uintptr_t)(ret->stack + ret->stacksize);
	*(uint32_t *)(ret->last_context + CONTEXT_TEB_STACKLIMIT_POS) =
		(uint32_t)(uintptr_t)(ret->stack);
	*(uint32_t *)(ret->last_context + CONTEXT_TEB_DEALLOC_POS) =
		(uint32_t)(uintptr_t)(ret->stack_region ? ret->stack_region : ret->stack);
	*(uint32_t *)(ret->last_context + CONTEXT_TEB_FIBERDATA_POS) = 0;
	*(uint32_t *)(ret->last_context + CONTEXT_TEB_GUARANTEED_POS) = 0;
	#endif
#elif defined(__x86_64__) || defined(_M_X64)
	// Linux / macOS System V AMD64 ABI:
	// Stack grows downward.
	// Function entry requirement: (%rsp + 8) % 16 == 0.
	uintptr_t sp = (uintptr_t)(ret->stack + ret->stacksize);
	sp = (sp & ~0xFULL) - 8;

	*(long *)(ret->last_context + CONTEXT_RIP_POS) = (long)meng_trampoline;
	*(long *)(ret->last_context + CONTEXT_RSP_POS) = (long)sp;
	*(long *)(ret->last_context + CONTEXT_RBP_POS) = (long)sp;
#elif defined(__aarch64__) || defined(_M_ARM64)
	// ARM64 AAPCS64
	uintptr_t sp = (uintptr_t)(ret->stack + ret->stacksize);
	sp = sp & ~0xFULL;

	*(long *)(ret->last_context + CONTEXT_LR_POS) = (long)meng_trampoline;
	*(long *)(ret->last_context + CONTEXT_FP_POS) = (long)sp;
	*(long *)(ret->last_context + CONTEXT_SP_POS) = (long)sp;
#elif defined(__i386__) || defined(_M_IX86)
	uintptr_t sp = (uintptr_t)(ret->stack + ret->stacksize);
	sp = (sp & ~0xFULL) - 16;

	*(long *)(ret->last_context + CONTEXT_RIP_POS) = (long)meng_trampoline;
	*(long *)(ret->last_context + CONTEXT_RSP_POS) = (long)sp;
	*(long *)(ret->last_context + CONTEXT_RBP_POS) = (long)sp;
#endif
}

MENG_API meng * meng_create(meng_main func, size_t stacksize, const void * arg, size_t argsize)
{
	if (!func)
		return nullptr;

	if (stacksize == 0)
		stacksize = MENG_DEFAULT_STACK_SIZE;

	if (!size_align_up(stacksize, 16, &stacksize))
		return nullptr;

	if (stacksize < MENG_MIN_STACK_SIZE || stacksize > MENG_MAX_STACK_SIZE)
		return nullptr;

	size_t wrapargsize = 0;
	if (argsize > 0)
	{
		if (argsize > MENG_MAX_ARG_SIZE)
			return nullptr;
		if (!size_align_up(argsize, 16, &wrapargsize))
			return nullptr;
	}

	size_t ctrl_size = 0;
	if (!size_add(sizeof(meng), wrapargsize, &ctrl_size))
		return nullptr;

	size_t region_need = 0;
	if (!size_add((size_t)MENG_CANARY_SIZE, stacksize, &region_need))
		return nullptr;
	if (!size_add(region_need, (size_t)CONTEXT_SIZE * 2, &region_need))
		return nullptr;
	/* slack so the canary / stack can be 16-byte aligned */
	if (!size_add(region_need, 16, &region_need))
		return nullptr;

	size_t region_size = region_need;
	int use_guard = 0;
#if MENG_GUARD_PAGE
	use_guard = 1;
	size_t page = meng_page_size();
	if (page == 0 || (page & (page - 1)) != 0)
		page = 4096;
	size_t with_guard = 0;
	if (!size_add(page, region_need, &with_guard))
		return nullptr;
	if (!size_align_up(with_guard, page, &region_size))
		return nullptr;
#endif

	meng * ret = (meng *)meng_malloc(ctrl_size);
	if (!ret)
		return nullptr;
	memset(ret, 0, ctrl_size);

	uint32_t flags = 0;
	void * region = nullptr;
	if (use_guard)
	{
		int hook_failed = 0;
		region = alloc_stack_region(region_size, &flags, &hook_failed);
		if (!region && hook_failed)
		{
			MFREE(ret);
			return nullptr;
		}
		if (!region)
		{
			/* mmap/VirtualAlloc failed: fall back to malloc without a guard page. */
			region_size = region_need;
			flags = 0;
			region = meng_malloc(region_size);
		}
	}
	else
	{
		region = meng_malloc(region_size);
	}

	if (!region)
	{
		MFREE(ret);
		return nullptr;
	}
	/* Do not touch a PROT_NONE / PAGE_NOACCESS guard page. */
	if (flags & MENG_FLAG_GUARD_PAGE)
	{
		size_t page = meng_page_size();
		memset((char *)region + page, 0, region_size - page);
	}
	else
	{
		memset(region, 0, region_size);
	}

	ret->func = func;
	ret->stacksize = stacksize;
	ret->argsize = argsize;
	ret->status = ms_start;
	ret->magic = MENG_MAGIC;
	ret->flags = flags;
	ret->stack_region = region;
	ret->stack_region_size = region_size;

	char * ptr = (char *)ret + sizeof(meng);
	if (arg && argsize > 0)
	{
		memcpy(ptr, arg, argsize);
		ret->arg = ptr;
	}
	else
	{
		ret->arg = nullptr;
	}

	char * p = (char *)region;
	if (flags & MENG_FLAG_GUARD_PAGE)
		p += meng_page_size();

	uintptr_t addr = (uintptr_t)p;
	addr = (addr + 15) & ~(uintptr_t)15;
	write_canary((char *)addr);
	ret->stack = (char *)addr + MENG_CANARY_SIZE;
	ret->father_context = ret->stack + stacksize;
	ret->last_context = ret->father_context + CONTEXT_SIZE;

	setup_initial_context(ret);
	return ret;
}

MENG_API void meng_run(meng * m)
{
	if (!m)
		return;
	if (m->magic != (uint32_t)MENG_MAGIC)
	{
		assert(m->magic == (uint32_t)MENG_MAGIC);
		return;
	}
	if (!status_cas(m, ms_start, ms_running))
	{
		if (status_load(m) == ms_running)
			meng_contract_fail("meng_run on a running coroutine");
		return;
	}

	meng * old = g_current_meng;
	g_current_meng = m;

#if defined(_WIN32)
	/* Convert on the OS thread stack immediately before the swap.
	 * Publish g_current_meng first: Windows MinGW Release previously
	 * validated this order (f5d7607). If conversion fails, roll the
	 * TLS publish and status back so the handle stays restartable. */
	if (!meng_ensure_thread_is_fiber())
	{
		g_current_meng = old;
		status_store(m, ms_start);
		meng_contract_fail("ConvertThreadToFiber failed");
		return;
	}
	/* Enter under this thread's real fiber pointer so NtTib.FiberData
	 * stays consistent with SameTebFlags.HasFiberData after
	 * ConvertThreadToFiber, including when the handle later resumes
	 * on a different std::thread. */
#if defined(__x86_64__) || defined(_M_X64)
	*(uintptr_t *)(m->last_context + CONTEXT_TEB_FIBERDATA_POS) =
		(uintptr_t)GetCurrentFiber();
#else
	*(uint32_t *)(m->last_context + CONTEXT_TEB_FIBERDATA_POS) =
		(uint32_t)(uintptr_t)GetCurrentFiber();
#endif
#endif
	swap_context(m->father_context, m->last_context);

	if (status_load(m) != ms_end)
		status_store(m, ms_start);
	g_current_meng = old;

	meng_check_canary(m);
}

MENG_API bool meng_end(meng * m)
{
	return !m || status_load(m) == ms_end;
}

MENG_API void meng_delete(meng * m)
{
	if (!m)
		return;
	if (m->magic != (uint32_t)MENG_MAGIC)
	{
		assert(m->magic == (uint32_t)MENG_MAGIC);
		return;
	}
	if (status_load(m) == ms_running)
	{
		meng_contract_fail("meng_delete on a running coroutine");
		return;
	}

	meng_check_canary(m);

	void * region = m->stack_region;
	size_t region_size = m->stack_region_size;
	uint32_t flags = m->flags;
	m->magic = 0;
	m->stack_region = nullptr;
	m->stack = nullptr;
	free_stack_region(region, region_size, flags);
	MFREE(m);
}

MENG_API void meng_yield(meng * m)
{
	if (!m)
		return;
	if (m->magic != (uint32_t)MENG_MAGIC)
	{
		assert(m->magic == (uint32_t)MENG_MAGIC);
		return;
	}
	if (m != g_current_meng)
	{
		meng_contract_fail("meng_yield on a handle that is not current");
		return;
	}
	swap_context(m->last_context, m->father_context);
}

MENG_API meng * meng_running(void)
{
	return g_current_meng;
}

MENG_API void meng_yield_current(void)
{
	if (g_current_meng)
	{
		meng_yield(g_current_meng);
	}
}

MENG_API void * meng_get_arg(meng * m)
{
	return m ? m->arg : nullptr;
}

MENG_API size_t meng_get_arg_size(meng * m)
{
	return m ? m->argsize : 0;
}

MENG_API size_t meng_get_stack_size(meng * m)
{
	return m ? m->stacksize : 0;
}

MENG_API bool meng_has_guard_page(const meng * m)
{
	return m && (m->flags & MENG_FLAG_GUARD_PAGE) != 0;
}
