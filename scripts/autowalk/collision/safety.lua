-- The stock harness samples positions too sparsely to distinguish a ramp from a fall.
local self = require('openmw.self')
local Actor = require('openmw.types').Actor
local t = 0
local initialHealth, peak
local airborne, dropped, hurt, wet = false, false, false, false
local onDeck = false
local sampleStart
local updates, nextSample = 0, 0.5

return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    if t < 4.8 then return end
    -- A frame cap is only an upper bound. Count updates after the five-second placement delay.
    if sampleStart then
        updates = updates + 1
        if t - sampleStart >= nextSample then
            print('Collision updates', updates, t - sampleStart)
            nextSample = nextSample + 2
        end
    elseif t >= 5 then
        sampleStart = t
    end
    local pos = self.position
    local z = pos.z
    if not onDeck and math.abs(pos.x + 19296) < 70 and math.abs(pos.y + 12960) < 180 and z > 180 then
        print('Collision bridge deck', pos)
        onDeck = true
    end
    local hp = Actor.stats.dynamic.health(self).current
    if not initialHealth then
        initialHealth, peak = hp, z
        print('Collision safety ready', hp, z, self.rotation:getYaw())
    end
    if not hurt and initialHealth - hp > 0.1 then
        print('Collision lost health', initialHealth - hp, self.position)
        hurt = true
    end
    if not wet and Actor.isSwimming(self) then
        print('Collision swimming', self.position)
        wet = true
    end
    local ground = Actor.isOnGround(self)
    if not ground then
        airborne = true
        peak = math.max(peak, z)
    end
    if airborne and not dropped and peak - z > 200 then
        print('Collision large drop', peak, self.position)
        dropped = true
    end
    if ground then
        airborne, peak = false, z
    end
end}}
