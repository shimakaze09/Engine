-- Seeded for tools/ci/check_lua_types.py: a script passing its own
-- property where its type does not fit, which the checker must report,
-- so the property overloads of engine.get_property are shown typed.
local M = {}

M.properties = {
    lives = 3,
    gait = { type = "enum", values = { "walk", "run" } },
}

---@param self Entity
function M.on_update(self)
    engine.set_name(self, engine.get_property(self, "lives"))
end

return M
