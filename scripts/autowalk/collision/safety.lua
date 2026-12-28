-- Watch every simulation update for brief drops, swimming and health loss between trace samples.
local self = require('openmw.self')
local nearby = require('openmw.nearby')
local util = require('openmw.util')
local Actor = require('openmw.types').Actor
local t = 0
local initialHealth, peak, lastHealth
local spellsDuringLoss = {}
local airborne, dropped, hurt, wet = false, false, false, false
local onDeck = false
local sampleStart
local updates, nextSample = 0, 0.5
local damage, nextTick = 0, 0

-- Only the two hazard fixtures inflict damage. One applies a burst
-- underwater. The other splits it across the transition back to land.
local function damageField()
    local swimming = Actor.isSwimming(self)
    if damage >= 12 or t < nextTick then return end
    if (hazard == 'swim' or damage == 0) and not swimming then return end
    -- Body shape affects how long the player wades. Wait for shore
    -- recovery to level the view before applying the final tick.
    if hazard == 'landing' and damage == 8
        and (swimming or not Actor.isOnGround(self) or math.abs(self.rotation:getPitch()) > 0.01) then return end
    local amount = 4
    local health = Actor.stats.dynamic.health(self)
    health.current = health.current - amount
    damage = damage + amount
    nextTick = t + (hazard == 'landing' and 0.18 or 0.12)
    print('Collision hazard tick', amount, swimming, self.position)
end

-- Keep combat damage visible alongside falls and drowning. This observer
-- never changes the attack or disables damage.
require('openmw.interfaces').Combat.addOnHitHandler(function(attack)
    if attack.successful then
        local attacker = attack.attacker
        print('Collision combat hit', attacker and attacker.recordId or 'unknown', self.position)
    end
end)

-- Measure exposure before the crate appears. A deck over deep water is
-- safe footing, so test the first surface from above, not the sea bed.
local function waterOnSides(pos)
    local level = self.cell.waterLevel
    if not level then return 0, 0 end
    local ahead = util.vector3(obstacle[1] - pos.x, obstacle[2] - pos.y, 0):normalize()
    local right = util.vector3(ahead.y, -ahead.x, 0)
    local mask = nearby.COLLISION_TYPE
    local options = {collisionType = mask.World + mask.Door + mask.HeightMap}
    local function distance(side)
        for offset = 20, 500, 20 do
            local p = pos + right * (offset * side)
            local floor = nearby.castRay(p + util.vector3(0, 0, 50), p - util.vector3(0, 0, 1024), options)
            if not floor.hit or floor.hitPos.z < level - 140 then return offset end
        end
        return 0
    end
    return distance(-1), distance(1)
end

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
    if hazard ~= '' then damageField() end
    local z = pos.z
    if not onDeck and math.abs(pos.x + 19296) < 70 and math.abs(pos.y + 12960) < 180 and z > 180 then
        print('Collision bridge deck', pos)
        onDeck = true
    end
    local hp = Actor.stats.dynamic.health(self).current
    if not initialHealth then
        initialHealth, peak = hp, z
        print('Collision safety ready', hp, z, self.rotation:getYaw())
        if obstacle then print('Collision deep water', waterOnSides(pos)) end
        if lastRow then
            -- Probe the same part of the runout in both deck fixtures.
            local p = util.vector3(36100, -75342, 350)
            local hit = nearby.castRay(p, p - util.vector3(0, 0, 1200))
            if hit.hit and hit.hitObject and hit.hitObject.recordId == 'crate_01' then
                print('Collision step runout supported', hit.hitPos)
            elseif hit.hit and self.cell.waterLevel and hit.hitPos.z < self.cell.waterLevel - 140 then
                print('Collision step runout exposed', hit.hitPos)
            end
        end
        if blockRoad then
            local centre = util.vector3(256, -64256, 264)
            local hit = nearby.castRay(centre + util.vector3(0, 0, 200), centre)
            if hit.hit and hit.hitObject and hit.hitObject.recordId == 'crate_01' then
                print('Collision blocked road centre', hit.hitPos)
            end
        end
    end
    -- An incoming spell can hurt without a weapon hit. Record temporary
    -- effects present during a decrease, including buffs. Never subtract
    -- damage or infer a cause from this observation.
    if lastHealth and hp < lastHealth then
        for _, spell in pairs(Actor.activeSpells(self)) do
            if spell.temporary and not spellsDuringLoss[spell.activeSpellId] then
                spellsDuringLoss[spell.activeSpellId] = true
                local caster = spell.caster
                local source = caster and caster:isValid() and caster.recordId or '?'
                print('Collision spell during loss', spell.id, source, self.position)
            end
        end
    end
    lastHealth = hp
    if not hurt and initialHealth - hp > 0.001 then
        print('Collision lost health', initialHealth - hp, self.position)
        hurt = true
    end
    -- Keep every entry. The player can leave one approved crossing
    -- and unexpectedly start swimming again on a later land leg.
    local swimming = Actor.isSwimming(self)
    if swimming and not wet then
        print('Collision swimming', self.position)
    end
    wet = swimming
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
