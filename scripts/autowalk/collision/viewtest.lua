-- Separate pre-start camera changes from extra loading time. Only used in fresh test profiles.
local self = require('openmw.self')
local camera = require('openmw.camera')
local types = require('openmw.types')
local core = require('openmw.core')
local Player = types.Player
local mode = camera.MODE
local switch = Player.CONTROL_SWITCH.VanityMode
local t = 0
local step = 0
local last

local function label(m)
    if m == mode.FirstPerson then return 'first' end
    if m == mode.ThirdPerson then return 'third' end
    if m == mode.Vanity then return 'vanity' end
    return tostring(m)
end

return {engineHandlers = {
    onUpdate = function(dt)
        t = t + dt
        if t < 0.6 or step ~= 0 then return end
        if viewTest ~= 'observe' then Player.setControlSwitch(self, switch, false) end
        print('Collision camera setup', viewTest, core.getGMST('fVanityDelay'))
        step = 1
    end,
    onFrame = function()
        if step == 0 then return end
        local m = camera.getMode()
        if last ~= m then
            print('Collision view', t, label(m), Player.getControlSwitch(self, switch))
            last = m
        end
        if viewTest == 'cycle' then
            if step == 1 and t >= 2.2 then
                camera.setMode(mode.ThirdPerson)
                step = 2
            elseif step == 2 and t >= 2.7 then
                camera.setMode(mode.FirstPerson)
                step = 3
            end
        end
    end
}}
