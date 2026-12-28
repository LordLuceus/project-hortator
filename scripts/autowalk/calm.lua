-- Optional exploration control for creatures and, when selected, NPCs.
-- Actors keep their collision. Scripts can still start a fight.
local self = require('openmw.self')
local types = require('openmw.types')
local ready = false
return {engineHandlers = {onUpdate = function()
    if ready then return end
    types.Actor.stats.ai.fight(self).base = 0
    ready = true
end}}
