-- Only the isolated test profile receives these effects. Timed cases use
-- real spells so the engine owns the countdown and changes in buoyancy.
local self = require('openmw.self')
local Actor = require('openmw.types').Actor
local t, swimTime = 0, 0
local applied = false
local firstWaterCell
local crossedDeepWater = false

-- Remove Water Walking when a shoal comes into reach. A timer alone
-- can leave the actor over either shallow or deep water from run to run.
local function watchBottom()
    local level = self.cell.waterLevel
    local pos = self.position
    if not level or math.abs(pos.z - level) > 2 then return end
    local nearby = require('openmw.nearby')
    local vec = require('openmw.util').vector3
    local mask = nearby.COLLISION_TYPE
    local floor = nearby.castRay(pos + vec(0, 0, 5), pos - vec(0, 0, 130),
        {collisionType = mask.World + mask.Door + mask.HeightMap})
    if not floor.hit then
        crossedDeepWater = true
    elseif crossedDeepWater and level - floor.hitPos.z <= 85 and level - floor.hitPos.z >= 45 then
        Actor.activeEffects(self):modify(-1, 'WaterWalking')
        print('Crossing wade', pos, floor.hitPos)
        wade = false
    end
end

local function apply()
    if burden > 0 then
        Actor.activeEffects(self):modify(burden, 'Burden')
        print('Crossing burden', burden)
    end
    if effect == 'restart' or effect == 'wounded' then
        Actor.stats.dynamic.health(self).current = effect == 'restart' and 54 or 25
    elseif effect == 'spell' or effect == 'healthy' then
        -- Match the same health and load with and without the real spell.
        Actor.stats.dynamic.health(self).current = 60
        if effect == 'spell' then
            Actor.activeSpells(self):add({id = 'slowfall', effects = {{index = 0}}})
        end
    elseif effect == 'long' then
        if healthy then Actor.stats.dynamic.health(self).current = 60 end
        Actor.activeSpells(self):add({
            id = 'slowfall',
            effects = {{index = 0, duration = duration or 60, magnitudeMin = 1, magnitudeMax = 1}},
        })
    elseif duration and (effect == 'WaterBreathing' or effect == 'Levitate' or effect == 'Jump') then
        local spells = {WaterBreathing = 'water breathing', Levitate = 'levitate', Jump = 'jump'}
        local magnitude = effect == 'Jump' and 50 or 1
        Actor.activeSpells(self):add({
            id = spells[effect],
            effects = {{index = 0, duration = duration, magnitudeMin = magnitude, magnitudeMax = magnitude}},
        })
    elseif duration then
        Actor.activeSpells(self):add({
            id = 'water walking',
            effects = {{index = 0, duration = duration}},
        })
    elseif effect ~= '' then
        Actor.activeEffects(self):modify(1, effect)
    end
    if healthOverride then Actor.stats.dynamic.health(self).current = healthOverride end
    local source = effect == 'spell' and 'default' or effect == 'long' and 60 or 'permanent'
    if effect == 'healthy' then source = 'no spell' end
    print('Crossing effect applied', effect, duration or source, t, self.position)
end

return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    -- Exhaust an already tired swimmer. Use the normal knockout and
    -- drowning mechanics, with no direct changes to health in the water.
    if effect == 'collapse' then
        if not applied and t >= 2.6 then
            if Actor.isSwimming(self) then
                Actor.stats.dynamic.fatigue(self).current = -20
                print('Crossing fatigue collapse', self.position)
                applied = true
            else
                Actor.stats.dynamic.health(self).current = healthOverride
                Actor.stats.dynamic.fatigue(self).current = 1
            end
        end
        return
    end
    -- Make loss during combat deterministic without relying on a weapon roll.
    if effect == 'attack' then
        if not applied and t >= 5 and self.position.y > -76120 then
            local health = Actor.stats.dynamic.health(self)
            health.current = health.current - 3
            applied = true
        end
        return
    end
    -- Take unrelated damage on the lower platform. Approval of a fall
    -- must never silence the damage monitor for another source.
    if effect == 'hit' then
        if not applied and t >= 5 and self.position.z < 400 and Actor.isOnGround(self) then
            local health = Actor.stats.dynamic.health(self)
            health.current = health.current - 12
            print('Crossing unrelated damage', self.position)
            applied = true
        end
        return
    end
    -- Make the warning go stale while the player is listening.
    if change and t >= 2.6 and math.floor(t * 3) ~= math.floor((t - dt) * 3) then
        apply()
    end
    -- Remove a lasting spell in mid-air, after the player took the drop.
    if applied and dispel and self.position.z < 400 then
        Actor.activeEffects(self):modify(-1, 'WaterWalking')
        print('Crossing dispelled', self.position)
        dispel = false
    end
    if applied and wade then watchBottom() end
    if applied or change then return end
    if Actor.isSwimming(self) and t >= 5 then
        firstWaterCell = firstWaterCell or self.cell
        swimTime = swimTime + dt
    end
    local ready = swimTime > 2 and (not nextCell or self.cell ~= firstWaterCell)
    if (during and ready) or (not during and t >= 2.6) then
        apply()
        applied = true
    end
end}}
