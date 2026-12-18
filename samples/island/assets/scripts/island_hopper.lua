-- assets/scripts/island_hopper.lua
--
-- Island Hopper template controller. Preloads the bundled prop meshes the
-- scene references, runs the collect-a-thon loop (spinning coin pickups,
-- the bonus gem, the goal check), plays the pickup/win/splash sounds, and
-- saves the best completion time through engine.save_data. This is a
-- scene-singleton controller (one entity, addressed by name), so its state
-- stays module-local; sound handles are re-acquired on hot reload because
-- a reloaded chunk starts with nil handles.
local M = {}

-- The controller's own values, shown in the Inspector: the level's rules
-- and the names of the entities it plays with.
M.properties = {
    coin_count = { type = "integer", default = 8, min = 0,
                   tooltip = "Coins to collect: entities named the coin prefix followed by 1, 2, 3 ..." },
    coin_prefix = { type = "string", default = "Coin",
                    tooltip = "Name of each coin before its number" },
    pickup_radius = { type = "float", default = 0.9, min = 0.0,
                      tooltip = "How close the player must come to collect a pickup" },
    goal_name = { type = "string", default = "Goal",
                  tooltip = "Name of the entity the player must reach" },
    goal_radius = { type = "float", default = 1.6, min = 0.0,
                    tooltip = "How close to the goal ends the run" },
    player_name = { type = "string", default = "Player",
                    tooltip = "Name of the player entity" },
}

local PRELOAD_MESHES = {
    "assets/props/tree_trunk.mesh", "assets/props/tree_canopy.mesh",
    "assets/props/rock_large.mesh", "assets/props/rock_small.mesh",
    "assets/props/crate.mesh", "assets/props/barrel.mesh",
    "assets/props/bush.mesh", "assets/props/mushroom.mesh",
    "assets/props/signpost.mesh", "assets/props/plank.mesh",
    "assets/props/coin.mesh", "assets/props/gem.mesh",
    "assets/props/platform_square.mesh", "assets/props/platform_round.mesh",
    "assets/props/flag_pole.mesh", "assets/props/flag_banner.mesh",
}

local g_time = 0.0
local g_coins = 0
local g_gem_taken = false
local g_won = false
local g_splashed = false
local g_spin = 0.0
local g_pickup_sound = nil
local g_win_sound = nil
local g_splash_sound = nil

-- Loads the effect sounds; safe to call again after a hot reload (handles
-- are never serialized, so the replacement chunk must re-acquire them).
local function acquire_sounds()
    g_pickup_sound = engine.load_sound("assets/sounds/pickup.wav")
    g_win_sound = engine.load_sound("assets/sounds/win.wav")
    g_splash_sound = engine.load_sound("assets/sounds/splash.wav")
end

-- Preserves progress and transient effect state across a script hot reload.
function M.on_save_state(_self)
    return { time = g_time, coins = g_coins, gem = g_gem_taken, won = g_won,
             spin = g_spin, splashed = g_splashed }
end

-- Restores progress after a script hot reload and re-acquires the sound
-- handles; the ambient music keeps playing, so it is not restarted here.
function M.on_reload(_self, state)
    if type(state) == "table" then
        g_time = state.time or 0.0
        g_coins = state.coins or 0
        g_gem_taken = state.gem == true
        g_won = state.won == true
        g_spin = state.spin or 0.0
        g_splashed = state.splashed == true
    end
    acquire_sounds()
end

-- Requests the bundled meshes, loads the effect sounds, and starts the
-- ambient loop and the run timer.
---@param self Entity
function M.on_begin_play(self)
    local coin_count = engine.get_property(self, "coin_count")
    for i = 1, #PRELOAD_MESHES do
        engine.load_asset_async(PRELOAD_MESHES[i], 2)
    end

    acquire_sounds()

    engine.set_bus_volume("music", 0.30)
    engine.play_music("assets/sounds/waves.wav", 1.0, true)

    local saved = engine.load_data()
    if type(saved) == "table" and saved.best_time ~= nil then
        engine.log(string.format("Island Hopper - best time %.1fs. Collect %d coins, then reach the flag!",
            saved.best_time, coin_count))
    else
        engine.log(string.format("Island Hopper - collect %d coins, then reach the flag!",
            coin_count))
    end
end

-- Plays a positional one-shot when the sound loaded.
local function play_at(sound, x, y, z, gain)
    if sound ~= nil and sound ~= 0 then
        engine.play_sound_at(sound, x, y, z, gain)
    end
end

-- Collects one named pickup when the player is close enough; returns true
-- when the entity was taken.
local function try_pickup(name, px, py, pz, sound, radius)
    local e = engine.find_entity_by_name(name)
    if e == nil then
        return false
    end
    local x, y, z = engine.get_position(e)
    if x == nil then
        return false
    end
    local dx, dy, dz = x - px, y - py, z - pz
    if dx * dx + dy * dy + dz * dz <= radius * radius then
        play_at(sound, x, y, z, 0.9)
        engine.destroy_entity(e)
        return true
    end
    return false
end

-- Spins and bobs one named pickup for readability at a distance.
local function animate_pickup(name, angle)
    local e = engine.find_entity_by_name(name)
    if e ~= nil then
        engine.set_rotation(e, quat.angle_axis(angle, vec3.up))
    end
end

-- Announces the win once: jingle, best-time bookkeeping, saved slot.
local function finish_run(player)
    g_won = true
    local px, py, pz = engine.get_position(player)
    play_at(g_win_sound, px or 0.0, py or 0.0, pz or 0.0, 1.0)

    local total = g_time
    local saved = engine.load_data()
    local best = nil
    if type(saved) == "table" then
        best = saved.best_time
    end
    if best == nil or total < best then
        engine.save_data({ best_time = total })
        engine.log(string.format("YOU WIN! %.1fs - NEW BEST TIME!", total))
    else
        engine.log(string.format("YOU WIN! %.1fs (best %.1fs)", total, best))
    end
    if g_gem_taken then
        engine.log("...and you found the bonus gem!")
    end
end

-- Drives pickups, the splash-out call, and the goal check every step.
---@param self Entity
function M.on_tick(self, dt)
    if g_won then
        return
    end
    g_time = g_time + dt
    g_spin = g_spin + dt * 2.5

    local player = engine.find_entity_by_name(
        engine.get_property(self, "player_name"))
    if player == nil then
        return
    end
    local px, py, pz = engine.get_position(player)
    if px == nil then
        return
    end

    local coin_count = engine.get_property(self, "coin_count")
    local coin_prefix = engine.get_property(self, "coin_prefix")
    local pickup_radius = engine.get_property(self, "pickup_radius")
    for i = 1, coin_count do
        local name = coin_prefix .. i
        animate_pickup(name, g_spin)
        if try_pickup(name, px, py, pz, g_pickup_sound, pickup_radius) then
            g_coins = g_coins + 1
            engine.log(string.format("Coin %d/%d", g_coins, coin_count))
        end
    end
    animate_pickup("Gem", g_spin * 1.4)
    if not g_gem_taken
        and try_pickup("Gem", px, py, pz, g_pickup_sound, pickup_radius) then
        g_gem_taken = true
        engine.log("Bonus gem collected!")
    end

    if py < -1.0 and not g_splashed then
        g_splashed = true
        play_at(g_splash_sound, px, py, pz, 0.9)
    elseif py > 0.0 then
        g_splashed = false
    end

    if g_coins >= coin_count then
        local goal = engine.find_entity_by_name(
            engine.get_property(self, "goal_name"))
        if goal ~= nil then
            local gx, gy, gz = engine.get_position(goal)
            if gx ~= nil then
                local dx, dy, dz = gx - px, gy - py, gz - pz
                local goal_radius = engine.get_property(self, "goal_radius")
                if dx * dx + dy * dy + dz * dz <= goal_radius * goal_radius then
                    finish_run(player)
                end
            end
        end
    end
end

return M
