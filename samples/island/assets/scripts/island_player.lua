-- assets/scripts/island_player.lua
--
-- Island Hopper player: a Character Controller moved by WASD/arrow keys,
-- falling under the script's own gravity and jumping from the ground on
-- space, as a Unity CharacterController script moves its character; it
-- rides moving ground by that ground's own displacement. It also drives
-- the animation through speed/jump parameters (footstep events play
-- positional audio), plays jump/land sounds, respawns from the water, and
-- runs a third-person follow camera: this script moves the scene's "Main
-- Camera" behind the player and turns it toward them, as a Unity follow
-- script moves its camera. A camera renders; it follows only because a
-- script moves it.
-- Reference pattern: one module table serves every entity on this script,
-- so per-entity state (vertical speed, airborne flag, ground sample) is
-- keyed by the entity handle (generation-checked, so reused slots never
-- alias); shared sound handles and the single footstep event handler stay
-- module-local and are re-acquired after a hot reload.
local M = {}

-- The player's own values, shown in the Inspector.
M.properties = {
    move_speed = { type = "float", default = 4.5, min = 0.0,
                   tooltip = "Running speed, in metres per second" },
    jump_velocity = { type = "float", default = 6.5, min = 0.0,
                      tooltip = "Upward speed a jump starts with" },
    camera_back = { type = "float", default = 6.5,
                    tooltip = "How far behind the player the camera follows" },
    camera_up = { type = "float", default = 3.5,
                  tooltip = "How far above the player the camera follows" },
}
local SPAWN = { x = 0.0, y = 0.15, z = 5.0 }

local g_instances = {}
local g_footstep = nil
local g_jump_sound = nil
local g_land_sound = nil
local g_handler_id = nil
local g_stale_handler_removed = false

-- Loads the effect sounds; safe to call again after a hot reload.
local function acquire_sounds()
    g_footstep = engine.load_sound("assets/sounds/footstep.wav")
    g_jump_sound = engine.load_sound("assets/sounds/jump.wav")
    g_land_sound = engine.load_sound("assets/sounds/land.wav")
end

-- Registers the shared footstep handler once per loaded module chunk; it
-- plays at the event entity's position, so one handler serves all players.
local function ensure_anim_handler()
    if g_handler_id ~= nil then
        return
    end
    g_handler_id = engine.on_anim_event_handler(function(entity, name)
        if name == "footstep" and entity ~= nil
            and g_footstep ~= nil and g_footstep ~= 0 then
            local x, y, z = engine.get_position(entity)
            if x ~= nil then
                engine.play_sound_at(g_footstep, x, y, z, 0.7)
            end
        end
    end)
end

-- Moves the scene's "Main Camera" behind and above the player and turns it
-- toward them. A scene without one has no camera to move, and shows
-- nothing, as it should: only a Camera renders the game.
---@param self Entity
local function follow_with_camera(self)
    local camera = engine.find_entity_by_name("Main Camera")
    local x, y, z = engine.get_position(self)
    if camera == nil or x == nil then
        return
    end
    engine.set_position(camera, x, y + engine.get_property(self, "camera_up"),
        z + engine.get_property(self, "camera_back"))
    engine.look_at(camera, x, y + 1.0, z)
end

-- A fresh player: at rest, not yet having landed anywhere.
local function new_instance()
    return { vy = 0.0, airborne = false, last_ground = nil }
end

-- Hooks footstep events to positional audio and frames the follow camera.
---@param self Entity
function M.on_begin_play(self)
    g_instances[self] = new_instance()
    acquire_sounds()
    ensure_anim_handler()

    follow_with_camera(self)
end

-- Preserves this player's movement state (and the module's event-handler
-- registration id) across a hot reload.
---@param self Entity
function M.on_save_state(self)
    local s = g_instances[self]
    if s == nil then
        return nil
    end
    return {
        vy = s.vy,
        airborne = s.airborne,
        last_ground = s.last_ground,
        handler_id = g_handler_id,
    }
end

-- Restores this player's movement state after a hot reload; the previous
-- chunk's footstep handler is removed exactly once before the replacement
-- registers so events never double-fire.
---@param self Entity
function M.on_reload(self, state)
    if type(state) == "table" then
        g_instances[self] = {
            vy = tonumber(state.vy) or 0.0,
            airborne = state.airborne == true,
            last_ground = state.last_ground,
        }
        if not g_stale_handler_removed and state.handler_id ~= nil then
            engine.remove_anim_event_handler(state.handler_id)
            g_stale_handler_removed = true
        end
    else
        g_instances[self] = new_instance()
    end
    acquire_sounds()
    ensure_anim_handler()
end

-- Releases this player's state so a reused entity slot starts fresh. Fires
-- on editor Stop, engine.new_scene, and engine.load_scene alike (#198), so
-- this is also the right place to persist anything that must survive a
-- level transition (e.g. via engine.save_data) — a top-level Lua global
-- would work too, since the VM persists across scene loads, but `self` and
-- every other entity handle die with this world and must not be kept.
---@param self Entity
function M.on_end_play(self)
    g_instances[self] = nil
end

-- The keys as a direction on the ground, at most one long.
local function input_direction()
    local move_x = 0.0
    local move_z = 0.0
    if engine.is_key_down(engine.KEY_LEFT) or engine.is_key_down(engine.KEY_A) then
        move_x = move_x - 1.0
    end
    if engine.is_key_down(engine.KEY_RIGHT) or engine.is_key_down(engine.KEY_D) then
        move_x = move_x + 1.0
    end
    if engine.is_key_down(engine.KEY_UP) or engine.is_key_down(engine.KEY_W) then
        move_z = move_z - 1.0
    end
    if engine.is_key_down(engine.KEY_DOWN) or engine.is_key_down(engine.KEY_S) then
        move_z = move_z + 1.0
    end
    local length_squared = move_x * move_x + move_z * move_z
    if length_squared > 1.0 then
        local inverse_length = 1.0 / math.sqrt(length_squared)
        move_x = move_x * inverse_length
        move_z = move_z * inverse_length
    end
    return move_x, move_z
end

-- Jumps from the ground on space, or lands: the sounds and the jump
-- animation parameter. Takes off with the jump's upward speed.
---@param self Entity
local function jump_or_land(self, s, grounded, x, y, z)
    if engine.is_key_pressed(engine.KEY_SPACE) and grounded then
        s.vy = engine.get_property(self, "jump_velocity")
        engine.set_anim_param(self, "jump", 1.0)
        if g_jump_sound ~= nil and g_jump_sound ~= 0 then
            engine.play_sound_at(g_jump_sound, x, y, z, 0.6)
        end
        s.airborne = true
    elseif grounded then
        if s.airborne then
            s.airborne = false
            if g_land_sound ~= nil and g_land_sound ~= 0 then
                engine.play_sound_at(g_land_sound, x, y, z, 0.5)
            end
        end
        engine.set_anim_param(self, "jump", 0.0)
    end
end

-- How far the ground the player stood on moved since the last step, so
-- the player rides it. The move below records where that ground was; the
-- step's physics then moved it, so the difference is the ground's own
-- displacement, carried whole.
local function ground_carry(s)
    local last = s.last_ground
    if last == nil or not engine.is_alive(last.id) then
        return 0.0, 0.0, 0.0
    end
    local gx, gy, gz = engine.get_position(last.id)
    if gx == nil then
        return 0.0, 0.0, 0.0
    end
    return gx - last.x, gy - last.y, gz - last.z
end

-- Movement, gravity, jump and animation parameters before each fixed
-- step, with the fixed delta: a step's input is the one a play recording
-- stores and replays. The Character Controller is not a rigid body, so
-- the script falls under the world's gravity itself, as Unity's does.
---@param self Entity
function M.on_fixed_tick(self, dt)
    if not engine.is_alive(self) then
        return
    end
    local s = g_instances[self]
    if s == nil then
        return
    end

    local x, y, z = engine.get_position(self)
    if x == nil then
        return
    end
    if y < -6.0 then
        engine.set_position(self, SPAWN.x, SPAWN.y, SPAWN.z)
        s.vy = 0.0
        s.last_ground = nil
        return
    end

    local move_x, move_z = input_direction()
    local move_speed = engine.get_property(self, "move_speed")
    local grounded = engine.is_grounded(self)
    if grounded and s.vy < 0.0 then
        s.vy = 0.0
    end
    jump_or_land(self, s, grounded, x, y, z)

    -- Gravity changes the speed before the move, as the solver integrates
    -- a body, so a fall or a jump follows the path a rigid body would.
    local _, gravity_y, _ = engine.get_gravity()
    s.vy = s.vy + (gravity_y or -9.81) * dt

    local carry_x, carry_y, carry_z = ground_carry(s)
    local now_grounded, collisions, ground = engine.move_character(self,
        move_x * move_speed * dt + carry_x,
        s.vy * dt + carry_y,
        move_z * move_speed * dt + carry_z)
    if now_grounded == nil then
        return
    end
    if now_grounded and s.vy < 0.0 then
        s.vy = 0.0
    end
    if (collisions & engine.COLLIDED_ABOVE) ~= 0 and s.vy > 0.0 then
        s.vy = 0.0
    end
    if ground ~= nil then
        local gx, gy, gz = engine.get_position(ground)
        s.last_ground = gx ~= nil and { id = ground, x = gx, y = gy, z = gz } or nil
    else
        s.last_ground = nil
    end

    -- The walk animation tracks the player's own input, not the ground it
    -- rides, so riders idle while standing still.
    engine.set_anim_param(self, "speed", math.sqrt(move_x * move_x + move_z * move_z))
end

-- The follow camera once per rendered frame, after the frame's steps, so
-- it frames where the player was drawn.
---@param self Entity
function M.on_tick(self, _dt)
    if engine.is_alive(self) and g_instances[self] ~= nil then
        follow_with_camera(self)
    end
end

return M
