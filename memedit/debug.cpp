#include "stdafx.h"
#include "debug.h"
#include "lua_obj.h"

#if !defined(_WIN32)
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#endif

// std::string layout differs by ABI. MSVC (32-bit Windows game) stores the length
// at 0x10 with SSO chars inline at offset 0. The 64-bit native Linux game is built
// with the OLD libstdc++ copy-on-write ABI (_GLIBCXX_USE_CXX11_ABI=0): the object
// is a single pointer _M_p to the char data, and the Rep header {length, capacity,
// refcount} sits immediately before it, so length = *(size_t*)(_M_p - COW_REP_OFF).
#if defined(_WIN32)
const size_t STRING_LENGTH = 0x10;
#else
const size_t COW_REP_OFF = 0x18;  // sizeof(_Rep) = 3 * 8 bytes, ahead of the data
#endif

int get_object_address(lua_State* L) {
	lua_obj obj(L, 1);
	lua_pushinteger(L, obj.getAddr());
	return 1;
}

bool is_ascii(unsigned char c) {
	return c <= 0x7F;  // unsigned char is always >= 0
}

bool is_ascii(size_t addr, size_t size) {
	for (size_t c = 0x0; c < size + 0x1; c++)
		if (!is_ascii(*(unsigned char*)(addr + c)))
			return false;

	return true;
}

bool has_access_to_memory(size_t addr, size_t size) {
	if (size == 0)
		return true;
#if defined(_WIN32)
	return (!IsBadReadPtr((void*)addr, size));
#else
	// No IsBadReadPtr on Linux. Probe readability without faulting: ask the kernel
	// to copy the bytes into a pipe. write() validates the source buffer and
	// returns EFAULT (n < 0) for unreadable memory instead of crashing. Drain what
	// was written so the (nonblocking) pipe never fills across repeated probes.
	// The scanner runs single-threaded on the game's frame thread, so a static
	// pipe is safe. Falls back to "inaccessible" if the pipe cannot be created.
	static int probe_fds[2] = { -1, -1 };
	if (probe_fds[0] < 0) {
		if (pipe(probe_fds) != 0)
			return false;
		fcntl(probe_fds[0], F_SETFL, O_NONBLOCK);
		fcntl(probe_fds[1], F_SETFL, O_NONBLOCK);
	}
	ssize_t written = write(probe_fds[1], (const void*)addr, size);
	if (written > 0) {
		char drain[256];
		ssize_t remaining = written;
		while (remaining > 0) {
			ssize_t got = read(probe_fds[0], drain, sizeof(drain));
			if (got <= 0)
				break;
			remaining -= got;
		}
	}
	return written == (ssize_t)size;
#endif
}

bool is_terminating_character(size_t addr) {
	return (*(unsigned char*)(addr) == '\0');
}

/*
	Makes a guess on whether an address is a string or not.
	Return table:
	0: definitely not a string.
	1: possible string < 16 characters and a terminating character.
	2: possible std::string >= 16 characters and a terminating character.
*/
int get_string_code(size_t addr) {
#if defined(_WIN32)
	// The whole std::string header must be readable before we dereference it -- a
	// bad candidate address would otherwise fault here during scanning.
	if (!has_access_to_memory(addr, sizeof(std::string)))
		return 0;

	size_t character_count = *(size_t*)(addr + STRING_LENGTH);

	if (character_count == 0 || character_count > 0xFF)
		return 0;

	// MSVC std::string: SSO chars are inline at offset 0; a long string stores its
	// data pointer at offset 0.
	if (character_count > 0xF)
		addr = *(size_t*)addr;
#else
	// libstdc++ COW std::string: the object is a single pointer _M_p to the chars;
	// the length lives in the Rep header just before the data (_M_p - COW_REP_OFF).
	if (!has_access_to_memory(addr, sizeof(void*)))
		return 0;

	size_t data = *(size_t*)addr;
	if (data == 0 || !has_access_to_memory(data - COW_REP_OFF, COW_REP_OFF))
		return 0;

	size_t character_count = *(size_t*)(data - COW_REP_OFF);
	if (character_count == 0 || character_count > 0xFF)
		return 0;

	addr = data;
#endif

	// is_ascii and the terminator check read character_count + 1 bytes.
	if (!has_access_to_memory(addr, character_count + 1))
		return 0;

	if (!is_ascii(addr, character_count))
		return 0;

	if (!is_terminating_character(addr + character_count))
		return 0;

	return (character_count > 0xF) ? 2 : 1;
}

int is_address_not_pointer(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
	size_t size = luaL_checkinteger(L, 2);
#if defined(_WIN32)
	lua_pushboolean(L, IsBadReadPtr(addr, size));
#else
	// "not a pointer" == the address is not readable memory.
	lua_pushboolean(L, !has_access_to_memory((size_t)addr, size));
#endif
	return 1;
}

// These low-level readers are called by the scanner on candidate addresses that
// may be unmapped. On Windows the scanner's IsBadReadPtr checks guard them; on
// Linux an unreadable address faults, so each guards its own read and pushes nil
// (the scanner treats nil as "no match") instead of crashing the game.
int get_addr_int(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
	if (!has_access_to_memory((size_t)addr, sizeof(int))) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushinteger(L, *(int*)addr);
	return 1;
}

int get_addr_float(lua_State* L)
{
	void* addr = (void*)luaL_checkinteger(L, 1);
	if (!has_access_to_memory((size_t)addr, sizeof(float))) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushnumber(L, *(float*)addr);
	return 1;
}

int get_addr_bool(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
	if (!has_access_to_memory((size_t)addr, sizeof(bool))) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushboolean(L, *(bool*)addr);
	return 1;
}

int get_addr_byte(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
	if (!has_access_to_memory((size_t)addr, sizeof(unsigned char))) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushinteger(L, *(unsigned char*)addr);
	return 1;
}

// Read an 8-byte value. Required to follow pointers on the 64-bit native Linux
// game: getAddrInt reads only 4 bytes and truncates a 64-bit pointer to its low
// half (memedit was written for the 32-bit Windows game). Addresses fit exactly
// in Lua 5.1's double up to 2^53, well above the ~2^47 user-space range.
int get_addr_long(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
	if (!has_access_to_memory((size_t)addr, sizeof(int64_t))) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushinteger(L, (lua_Integer)*(int64_t*)addr);
	return 1;
}

int get_addr_string(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
#if defined(_WIN32)
	// Validate the std::string object header is readable before dereferencing it.
	if (!has_access_to_memory((size_t)addr, sizeof(std::string))) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, (static_cast<std::string*>(addr))->c_str());
#else
	// COW std::string: _M_p (offset 0) points straight at the null-terminated data.
	// Do not call the host's c_str() -- memedit.dll may be built with the modern
	// CXX11 ABI, which would misinterpret the game's COW string object.
	if (!has_access_to_memory((size_t)addr, sizeof(void*))) {
		lua_pushnil(L);
		return 1;
	}
	size_t data = *(size_t*)addr;
	if (data == 0 || !has_access_to_memory(data, 1)) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, (const char*)data);
#endif
	return 1;
}

#if !defined(_WIN32)
// A const char* field holds a raw pointer to a C-string (not a std::string). If
// addr holds such a pointer to a short ASCII, null-terminated string, return that
// pointer; otherwise 0. Recovers const char* fields (weapon/pawn class and
// animation names) on 64-bit Linux, which get_string_code does not detect.
static size_t get_c_string_ptr(size_t addr) {
	if (!has_access_to_memory(addr, sizeof(void*)))
		return 0;
	size_t ptr = *(size_t*)addr;
	if (ptr == 0 || !has_access_to_memory(ptr, 0x40))
		return 0;
	for (size_t i = 0; i < 0x40; i++) {
		unsigned char c = *(unsigned char*)(ptr + i);
		if (c == 0)
			return (i > 0) ? ptr : 0;  // non-empty, null-terminated
		if (!is_ascii(c))
			return 0;
	}
	return 0;  // no terminator within the probed window
}
#endif

int get_addr_value(lua_State* L) {
	void* addr = (void*)luaL_checkinteger(L, 1);
	int string_code = get_string_code((size_t)addr);

	if (string_code != 0) {
#if defined(_WIN32)
		// MSVC: SSO chars inline at addr (code 1); long string via pointer (code 2).
		lua_pushstring(L, (string_code == 1) ? (const char*)addr
		                                     : (const char*)(*(void**)addr));
#else
		// libstdc++ COW: _M_p (offset 0) points straight at the null-terminated chars.
		lua_pushstring(L, *(const char**)addr);
#endif
		return 1;
	}

#if !defined(_WIN32)
	size_t cptr = get_c_string_ptr((size_t)addr);
	if (cptr != 0) {
		lua_pushstring(L, (const char*)cptr);
		return 1;
	}
#endif

	if (has_access_to_memory((size_t)addr, sizeof(int)))
		lua_pushinteger(L, *(int*)addr);
	else
		// Unreadable candidate address during scanning; report nothing readable.
		lua_pushnil(L);

	return 1;
}

void add_debug_functions(lua_State* L) {
	if (!lua_istable(L, -1))
		luaL_error(L, "add_debug_functions failed: parent table does not exist");

	if (VERBOSE) {
		log(L, "Add isAddrNotPointer");
		log(L, "Add getObjAddr");
		log(L, "Add getAddrInt");
		log(L, "Add getAddrFloat");
		log(L, "Add getAddrBool");
		log(L, "Add getAddrByte");
		log(L, "Add getAddrString");
		log(L, "Add getAddrValue");
	}

	lua_pushstring(L, "isAddrNotPointer");
	lua_pushcfunction(L, is_address_not_pointer);
	lua_rawset(L, -3);

	lua_pushstring(L, "getObjAddr");
	lua_pushcfunction(L, get_object_address);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrInt");
	lua_pushcfunction(L, get_addr_int);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrFloat");
	lua_pushcfunction(L, get_addr_float);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrBool");
	lua_pushcfunction(L, get_addr_bool);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrByte");
	lua_pushcfunction(L, get_addr_byte);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrLong");
	lua_pushcfunction(L, get_addr_long);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrString");
	lua_pushcfunction(L, get_addr_string);
	lua_rawset(L, -3);

	lua_pushstring(L, "getAddrValue");
	lua_pushcfunction(L, get_addr_value);
	lua_rawset(L, -3);
}
