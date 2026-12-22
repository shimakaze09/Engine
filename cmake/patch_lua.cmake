# Applies the engine's local changes to the fetched Lua 5.4 source at
# configure time, before any of it compiles. There are two:
#
# - Read-only tables, the way the engine keeps scripts from changing its
#   API (decision 0029). A table marked read-only reads at full speed, with
#   no proxy or metamethod in the way, and every write to it -- an
#   assignment, rawset, table.insert, setmetatable -- raises "attempt to
#   modify a read-only table".
# - Room for a script's whole path in its errors. Lua describes a chunk in
#   LUA_IDSIZE bytes and cuts the front off a longer name, and the 60 it
#   ships with are fewer than many scripts' paths: a cut one names no file.
#
# Each change is a literal replacement that applies exactly once and is
# idempotent: an already-patched tree is left alone, and a tree holding
# neither text stops the configure, because a Lua update changed the code
# the change targets and it must be re-checked.

# Replaces `original` with `patched` in `file`, or confirms it is already
# patched. Line endings are normalized to LF first, so a CRLF checkout
# patches alike; a text may span lines and must occur exactly once.
function(engine_patch_lua_file file original patched description)
    file(READ "${file}" _content)
    string(REPLACE "\r\n" "\n" _content "${_content}")
    string(FIND "${_content}" "${patched}" _patchedAt)
    string(FIND "${_content}" "${patched}" _patchedLastAt REVERSE)
    if((NOT _patchedAt EQUAL -1) AND (_patchedAt EQUAL _patchedLastAt))
        return()
    endif()
    string(FIND "${_content}" "${original}" _originalAt)
    string(FIND "${_content}" "${original}" _originalLastAt REVERSE)
    if((_originalAt EQUAL -1) OR (NOT _originalAt EQUAL _originalLastAt)
       OR (NOT _patchedAt EQUAL -1))
        message(FATAL_ERROR
            "Lua patch '${description}' no longer applies to ${file}: the "
            "code it changes moved. Re-check it against the new Lua (what "
            "each change is for is at the top of cmake/patch_lua.cmake).")
    endif()
    string(REPLACE "${original}" "${patched}" _content "${_content}")
    file(WRITE "${file}" "${_content}")
    message(STATUS "Lua patched: ${description}")
endfunction()

# Patches the Lua tree at `lua_dir`.
function(engine_patch_lua lua_dir)
    # A chunk's description holds the longest path a script component names,
    # which scripting/src/script_chunk.cpp checks as it compiles.
    engine_patch_lua_file("${lua_dir}/luaconf.h"
        [==[
#define LUA_IDSIZE	60
]==]
        [==[
#define LUA_IDSIZE	128	/* engine: a script's whole path */
]==]
        "room for a script's whole path")
    # A table flag for read-only tables, in the one free bit of Table.flags.
    engine_patch_lua_file("${lua_dir}/lobject.h"
        [==[
#define setnorealasize(t)	((t)->flags |= BITRAS)
]==]
        [==[
#define setnorealasize(t)	((t)->flags |= BITRAS)

/* Engine: a table scripts may read but never write (bit 6 is free:
** the tag-method cache uses bits 0-5 and BITRAS bit 7). */
#define BITRO		(1 << 6)
#define isreadonly(t)		((t)->flags & BITRO)
#define setreadonly(t)		((t)->flags |= BITRO)
]==]
        "read-only table flag")
    # The fast track of a set: a read-only table never takes it.
    engine_patch_lua_file("${lua_dir}/lvm.h"
        [==[
/*
** Finish a fast set operation (when fast get succeeds).]==]
        [==[
/*
** Engine: the fast track of a set, which a read-only table never takes,
** so its writes reach 'luaV_finishset', which refuses them.
*/
#define luaV_fastsetget(L,t,k,slot,f) \
  (luaV_fastget(L,t,k,slot,f) && !isreadonly(hvalue(t)))

#define luaV_fastsetgeti(L,t,k,slot) \
  (luaV_fastgeti(L,t,k,slot) && !isreadonly(hvalue(t)))


/*
** Finish a fast set operation (when fast get succeeds).]==]
        "fast set tracks skip read-only tables")
    # The slow path of every set refuses a read-only table.
    engine_patch_lua_file("${lua_dir}/lvm.c"
        [==[
      Table *h = hvalue(t);  /* save 't' table */
      lua_assert(isempty(slot));  /* slot must be empty */
]==]
        [==[
      Table *h = hvalue(t);  /* save 't' table */
      if (l_unlikely(isreadonly(h)))  /* engine: refuse a read-only table */
        luaG_runerror(L, "attempt to modify a read-only table");
      lua_assert(isempty(slot));  /* slot must be empty */
]==]
        "finishset refuses read-only tables")
    # A set that follows a __newindex table takes the set track.
    engine_patch_lua_file("${lua_dir}/lvm.c"
        [==[
    if (luaV_fastget(L, t, key, slot, luaH_get)) {
      luaV_finishfastset(L, t, slot, val);]==]
        [==[
    if (luaV_fastsetget(L, t, key, slot, luaH_get)) {
      luaV_finishfastset(L, t, slot, val);]==]
        "__newindex chain set")
    # OP_SETTABUP takes the set track.
    engine_patch_lua_file("${lua_dir}/lvm.c"
        [==[
        if (luaV_fastget(L, upval, key, slot, luaH_getshortstr)) {
          luaV_finishfastset(L, upval, slot, rc);]==]
        [==[
        if (luaV_fastsetget(L, upval, key, slot, luaH_getshortstr)) {
          luaV_finishfastset(L, upval, slot, rc);]==]
        "OP_SETTABUP set track")
    # OP_SETTABLE takes the set track.
    engine_patch_lua_file("${lua_dir}/lvm.c"
        [==[
            ? (cast_void(n = ivalue(rb)), luaV_fastgeti(L, s2v(ra), n, slot))
            : luaV_fastget(L, s2v(ra), rb, slot, luaH_get)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]==]
        [==[
            ? (cast_void(n = ivalue(rb)), luaV_fastsetgeti(L, s2v(ra), n, slot))
            : luaV_fastsetget(L, s2v(ra), rb, slot, luaH_get)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]==]
        "OP_SETTABLE set track")
    # OP_SETI takes the set track.
    engine_patch_lua_file("${lua_dir}/lvm.c"
        [==[
        if (luaV_fastgeti(L, s2v(ra), c, slot)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]==]
        [==[
        if (luaV_fastsetgeti(L, s2v(ra), c, slot)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]==]
        "OP_SETI set track")
    # OP_SETFIELD takes the set track.
    engine_patch_lua_file("${lua_dir}/lvm.c"
        [==[
        if (luaV_fastget(L, s2v(ra), key, slot, luaH_getshortstr)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]==]
        [==[
        if (luaV_fastsetget(L, s2v(ra), key, slot, luaH_getshortstr)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]==]
        "OP_SETFIELD set track")
    # lua_setfield and lua_setglobal take the set track.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
  if (luaV_fastget(L, t, str, slot, luaH_getstr)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]==]
        [==[
  if (luaV_fastsetget(L, t, str, slot, luaH_getstr)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]==]
        "lua_setfield set track")
    # lua_settable takes the set track.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
  if (luaV_fastget(L, t, s2v(L->top.p - 2), slot, luaH_get)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]==]
        [==[
  if (luaV_fastsetget(L, t, s2v(L->top.p - 2), slot, luaH_get)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]==]
        "lua_settable set track")
    # lua_seti, and so table.insert and its kin, take the set track.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
  if (luaV_fastgeti(L, t, n, slot)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]==]
        [==[
  if (luaV_fastsetgeti(L, t, n, slot)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]==]
        "lua_seti set track")
    # rawset and lua_rawset refuse a read-only table.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
  t = gettable(L, idx);
  luaH_set(L, t, key, s2v(L->top.p - 1));]==]
        [==[
  t = gettable(L, idx);
  if (l_unlikely(isreadonly(t)))  /* engine: refuse a read-only table */
    luaG_runerror(L, "attempt to modify a read-only table");
  luaH_set(L, t, key, s2v(L->top.p - 1));]==]
        "rawset refuses read-only tables")
    # lua_rawseti refuses a read-only table.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
  t = gettable(L, idx);
  luaH_setint(L, t, n, s2v(L->top.p - 1));]==]
        [==[
  t = gettable(L, idx);
  if (l_unlikely(isreadonly(t)))  /* engine: refuse a read-only table */
    luaG_runerror(L, "attempt to modify a read-only table");
  luaH_setint(L, t, n, s2v(L->top.p - 1));]==]
        "rawseti refuses read-only tables")
    # A read-only table's metatable cannot be replaced.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
    case LUA_TTABLE: {
      hvalue(obj)->metatable = mt;]==]
        [==[
    case LUA_TTABLE: {
      if (l_unlikely(isreadonly(hvalue(obj))))  /* engine */
        luaG_runerror(L, "attempt to modify a read-only table");
      hvalue(obj)->metatable = mt;]==]
        "setmetatable refuses read-only tables")
    # The API that marks a table read-only and asks whether one is.
    engine_patch_lua_file("${lua_dir}/lapi.c"
        [==[
LUA_API int lua_setiuservalue (lua_State *L, int idx, int n) {]==]
        [==[
/* Engine: marks the table at 'idx' read-only, for good. */
LUA_API void lua_setreadonly (lua_State *L, int idx) {
  lua_lock(L);
  setreadonly(gettable(L, idx));
  lua_unlock(L);
}


/* Engine: whether the table at 'idx' is read-only. */
LUA_API int lua_isreadonly (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return ttistable(o) && isreadonly(hvalue(o));
}


LUA_API int lua_setiuservalue (lua_State *L, int idx, int n) {]==]
        "lua_setreadonly and lua_isreadonly")
    # The two engine functions declared.
    engine_patch_lua_file("${lua_dir}/lua.h"
        [==[
LUA_API int   (lua_setiuservalue) (lua_State *L, int idx, int n);]==]
        [==[
LUA_API int   (lua_setiuservalue) (lua_State *L, int idx, int n);
LUA_API void  (lua_setreadonly) (lua_State *L, int idx);  /* engine */
LUA_API int   (lua_isreadonly) (lua_State *L, int idx);  /* engine */]==]
        "read-only API declarations")
endfunction()
