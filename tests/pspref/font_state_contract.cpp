// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Saves and loads a font library around the opening, closing and state code of one version of
// sceFont.cpp, cut out by font_state_test.py. Everything that code touches is stood in for here.
// Prints one line per shape: its name, whether the load was accepted, whether nothing changed.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <type_traits>
#include <vector>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef u16 u16_le;
typedef u32 u32_le;
typedef float float_le;

struct PointerWrap {
	enum Mode { MODE_READ, MODE_WRITE } mode;
	enum Error { ERROR_NONE, ERROR_FAILURE } error = ERROR_NONE;
	std::vector<u8> &data;
	int version;  // written, and so read back
	size_t at = 0;
	PointerWrap(Mode m, std::vector<u8> &d, int v) : mode(m), data(d), version(v) {}
	int Section(const char *, int, int) { return version; }
	void SetError(Error e) { error = e; }
	void Bytes(void *p, size_t n) {
		if (mode == MODE_WRITE) data.insert(data.end(), (u8 *)p, (u8 *)p + n);
		else { memcpy(p, data.data() + at, n); at += n; }
	}
};
template <class T> std::enable_if_t<std::is_trivially_copyable<T>::value> Do(PointerWrap &p, T &v) { p.Bytes(&v, sizeof v); }
template <class T> void Do(PointerWrap &p, std::vector<T> &v) {
	u32 n = (u32)v.size();
	Do(p, n);
	v.resize(n);
	if (n) p.Bytes(v.data(), n * sizeof(T));
}

static u8 g_guest[0x10000];
template <class T> struct PSPPointer {
	u32 ptr;
	T *operator->() const { return (T *)(g_guest + ptr); }
	void operator=(u32 address) { ptr = address; }
};
struct LoadedFont {};
static std::map<u32, LoadedFont *> fontMap;
static std::vector<int> internalFonts(18);
enum { CORE_RUNNING, CORE_POWERDOWN };
static int coreState = CORE_RUNNING, actionPostAllocCallback;
struct PostAllocCallback { void SetFontLib(u32, u32) {} } g_action;
inline void *__KernelCreateAction(int) { return &g_action; }
template <class... A> void hleEnqueueCall(A &&...) {}
#define ERROR_LOG(...)
#include "cut_types.inc"

class FontLib {
public:
	FontLib() {}
	int GetListID() { return 0; }
	void CloseFont(LoadedFont *, bool) {}
	u32 userDataAddr() const { return 0; }
	u32 allocFuncAddr() const { return 0; }
	u32 freeFuncAddr() const { return 0; }
#include "cut_library.inc"
};

static bool Same(FontLib &a, FontLib &b) {
	std::vector<u8> x, y;
	PointerWrap p(PointerWrap::MODE_WRITE, x, 3), q(PointerWrap::MODE_WRITE, y, 3);
	a.DoState(p);
	b.DoState(q);
	return x == y;
}

static void Play(const char *name, FontLib &saved, int version = 3) {
	std::vector<u8> state;
	PointerWrap write(PointerWrap::MODE_WRITE, state, version);
	// An older version wrote less, but every version shares the start.
	saved.DoState(write);
	FontLib loaded;
	PointerWrap read(PointerWrap::MODE_READ, state, version);
	loaded.DoState(read);
	// What the title does next must work: a library that has memory again has its fonts again.
	const bool same = Same(saved, loaded);
	loaded.AllocDone(0x4000);
	const bool again = loaded.fonts_.size() == loaded.params_.numFonts && loaded.fontRefCount_.size() == loaded.fonts_.size()
		&& loaded.openAllocatedAddresses_.size() == loaded.fonts_.size() && loaded.handle_ == 0x4000;
	printf("%s %d %d %d\n", name, !read.error, same, again);
}

int main() {
	FontNewLibParams wanted{};
	auto library = [&](u32 fonts) { wanted.numFonts = fonts; return new FontLib(&wanted, 0); };
	for (u32 fonts : {4u, 9u, 40u, 0u}) {
		// The game's allocation runs, or gave it nothing: AllocDone never came.
		FontLib *l = library(fonts);
		Play("opening", *l);
		l->AllocDone(0x2000);
		Play("open", *l);
		l->Done();
		Play("closed", *l);
		l->Done();
		Play("closed-twice", *l);
	}
	for (int version : {1, 2}) {
		FontLib *l = library(4);
		Play("old-opening", *l, version);
		l->AllocDone(0x2000);
		Play("old-open", *l, version);
		l->Done();
		Play("old-closed", *l, version);
	}
	// What no library writes. Each has to be refused.
	auto broken = [&](const char *name, auto change, bool open) {
		FontLib *l = library(4);
		if (open) l->AllocDone(0x2000);
		else { l->AllocDone(0x2000); l->Done(); }
		change(*l);
		Play(name, *l);
	};
	broken("bad-open-empty", [](FontLib &l) { l.fonts_.clear(); l.fontRefCount_.clear(); l.openAllocatedAddresses_.clear(); }, true);
	broken("bad-open-short", [](FontLib &l) { l.fonts_.resize(3); l.fontRefCount_.resize(3); l.openAllocatedAddresses_.resize(3); }, true);
	broken("bad-open-fonts", [](FontLib &l) { l.fonts_.clear(); }, true);
	broken("bad-open-counts", [](FontLib &l) { l.fontRefCount_.clear(); }, true);
	broken("bad-open-addresses", [](FontLib &l) { l.openAllocatedAddresses_.clear(); }, true);
	broken("bad-closed-fonts", [](FontLib &l) { l.fonts_.resize(4); }, false);
	broken("bad-closed-counts", [](FontLib &l) { l.fontRefCount_.resize(4); }, false);
	broken("bad-closed-addresses", [](FontLib &l) { l.openAllocatedAddresses_.resize(1); }, false);
	broken("bad-closed-short", [](FontLib &l) { l.fonts_.resize(2); l.fontRefCount_.resize(2); l.openAllocatedAddresses_.resize(2); }, false);
}
