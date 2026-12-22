local world = require('openmw.world')
local Actor = require('openmw.types').Actor
local t = 0
local done = false
return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    local player = world.players[1]
    if done or t < 0.2 or not player or not player.cell then return end
    done = true
    -- Reproduce the MW-19 carried weight with inert ballast in the fresh test game.
    local tenths = math.floor((244.3 - Actor.getEncumbrance(player)) * 10 + 0.5)
    if tenths > 0 then world.createObject('ingred_muck_01', tenths):moveInto(player) end
end}}
