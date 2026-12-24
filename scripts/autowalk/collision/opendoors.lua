local util = require('openmw.util')
local world = require('openmw.world')
local types = require('openmw.types')
local doors = {}
local t = 0
local started = false
local checked = false

-- Use all three coordinates because two rooms in Andrano share x and y on different floors.
local pivots = {
    panel = {{4098.18, 3781.25, 15232}},
    pit = {{2752, 6908, 14016}, {2880, 6148, 14016}},
    chapel = {{3196, 5568, 13248}},
    lower = {{1600, 6404, 13632}},
    junction = {{1088, 5636, 13760}},
    skull = {{2624, 4868, 13248}},
}

local function matches(p)
    for _, q in ipairs(pivots[doorSetup]) do
        if math.abs(p.x - q[1]) < 2 and math.abs(p.y - q[2]) < 2 and math.abs(p.z - q[3]) < 2 then
            return true
        end
    end
    return false
end

return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    local player = world.players[1]
    if checked or t < 0.7 or not player or not player.cell then return end
    if doorSetup == 'bar' then
        if not started and t >= 2.2 then
            started = true
            for _, gate in ipairs(player.cell:getAll(types.Activator)) do
                if gate.recordId:lower() == 't_imp_furnr_bardoor_01' then
                    gate:activateBy(player)
                    doors[#doors + 1] = gate
                end
            end
        elseif t >= 4.5 then
            for _, gate in ipairs(doors) do
                -- The raised panel tilts past vertical. Check its orientation after the script runs.
                if math.abs((gate.rotation * util.vector3(0, 0, 1)).z) < 0.5 then
                    print('Collision open bar door', gate.position)
                end
            end
            checked = true
        end
        return
    end
    if not started then
        started = true
        for _, door in ipairs(player.cell:getAll(types.Door)) do
            if matches(door.position) then
                if open then door:activateBy(player) end
                doors[#doors + 1] = door
            end
        end
    elseif t >= 4.5 then
        for _, door in ipairs(doors) do
            local yaw = door.rotation:getYaw()
            local alignment = (doorSetup == 'chapel' or doorSetup == 'panel') and math.sin(yaw) or math.cos(yaw)
            if not open and math.abs(alignment) < 0.01 then
                print('Collision closed ' .. doorSetup .. ' door', door.position)
            elseif open and math.abs(alignment) > 0.999 then
                print('Collision open ' .. doorSetup .. ' door', door.position)
            end
        end
        checked = true
    end
end}}
