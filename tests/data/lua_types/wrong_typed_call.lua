-- Seeded for tools/ci/check_lua_types.py: a call whose arguments the
-- engine's Lua definitions type otherwise, which the language server's
-- checker must report, so the check over the sample is shown able to fail.
local entity = engine.find_entity_by_name("player")
engine.set_name("player", entity)
