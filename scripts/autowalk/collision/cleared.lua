local self = require('openmw.self')
local types = require('openmw.types')
local t = 0
local done = false
local checked = false
local slaughterfish = {slaughterfish = true, slaughterfish_small = true}
local smugglers = {['mulvisie othril'] = true, ['tanisie verethi'] = true, ['melar baram'] = true}
local hall = {['cristus lync'] = true, ['frink ruuz'] = true, ['surus velvus'] = true}
local dungeons = {
    ['Andrano Ancestral Tomb'] = true,
    ['Samarys Ancestral Tomb'] = true,
    ['Thalas Ancestral Tomb'] = true,
    ['Alas Ancestral Tomb'] = true,
    ['Dralas Ancestral Tomb'] = true,
    ['Mzahnch'] = true,
}
return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    if not self.cell then return end
    local cell = self.cell.name
    -- As in the tombs, isolate movement from attacks without changing player health or collision.
    local fish = clearFish and self.type == types.Creature and slaughterfish[self.recordId:lower()]
    if cell == 'Arkngthand, Hall of Centrifuge' then
        if self.type ~= types.NPC or not hall[self.recordId:lower()] then return end
    elseif cell == 'Addamasartus' then
        if self.type ~= types.Creature and not smugglers[self.recordId:lower()] then return end
    elseif not fish and not dungeons[cell] then
        return
    end
    if not done and t > 0.1 then
        types.Actor.stats.dynamic.health(self).current = 0
        done = true
    elseif not checked and t > 4.5 then
        print(fish and 'Collision cleared fish' or 'Collision corpse', self.recordId,
            types.Actor.isDead(self), types.Actor.isDeathFinished(self))
        checked = true
    end
end}}
