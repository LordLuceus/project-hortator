local self = require('openmw.self')
local types = require('openmw.types')
local nearby = require('openmw.nearby')
local vfs = require('openmw.vfs')
local Actor = types.Actor
local settings = require('openmw.storage').playerSection('SettingsOMWControls')
local t = 0
local set = false
local verified = false
local faced = false
-- Record the first crossing of a pillar even when it falls between trace samples.
local passages = {
    ['Alas Ancestral Tomb'] = {eastWest=false, plane=256, low=-729.84, high=-674.55, floor=-127},
    ['Dralas Ancestral Tomb'] = {eastWest=true, plane=-2208, low=-1530.36, high=-1473.12, floor=961},
}
local passage, startedBelow
local function belowPlane(p)
    return (passage.eastWest and p.x or p.y) < passage.plane
end
local function recordCrossing(p)
    local lateral = passage.eastWest and p.y or p.x
    local route = 'gap'
    if lateral < passage.low or lateral > passage.high then
        route = 'detour'
    elseif p.z > passage.floor + 35 then
        route = 'above'
    end
    print('Collision pillar crossing', route, p)
end

local function meshBytes(name)
    local file = assert(vfs.open('meshes/' .. name .. '.nif'))
    local size = file:seek('end')
    file:close()
    return size
end
return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    if not set and t >= 0.6 then
        print('Collision mesh bytes', meshBytes('base_anim'), meshBytes('xbase_anim'))
        settings:set('alwaysRun', alwaysRun)
        local attrs = Actor.stats.attributes
        attrs.speed(self).base = speed
        attrs.strength(self).base = 66
        attrs.agility(self).base = 54
        attrs.endurance(self).base = 50
        attrs.willpower(self).base = 30
        types.NPC.stats.skills.athletics(self).base = 43
        types.NPC.stats.skills.acrobatics(self).base = 52
        local hp = Actor.stats.dynamic.health(self)
        hp.base = 60
        hp.current = 51.2730865
        Actor.stats.dynamic.fatigue(self).current = fatigue
        set = true
    elseif not faced and t >= 3 then
        Actor.stats.dynamic.fatigue(self).current = fatigue
        self.controls.yawChange = heading - self.rotation:getYaw()
        faced = true
    elseif t < 4.8 and faced and fatigue < 200 then
        Actor.stats.dynamic.fatigue(self).current = fatigue
    elseif not verified and t >= 4.8 then
        print('Collision alwaysRun', settings:get('alwaysRun'), 'run', self.controls.run)
        print('Collision weight', Actor.getEncumbrance(self), 'capacity', Actor.getCapacity(self),
            'speed', Actor.getRunSpeed(self), 'fatigue', Actor.stats.dynamic.fatigue(self).current)
        local bounds = Actor.getPathfindingAgentBounds(self)
        local status = nearby.findPath(self.position, self.position, { agentBounds = bounds })
        print('Collision nav', status, 'missing', status == nearby.FIND_PATH_STATUS.NavMeshNotFound,
            'shape', bounds.shapeType, bounds.halfExtents, 'exterior', self.cell.isExterior)
        passage = passages[self.cell.name]
        if passage then startedBelow = belowPlane(self.position) end
        verified = true
    elseif passage and startedBelow ~= belowPlane(self.position) then
        recordCrossing(self.position)
        passage = nil
    end
end}}
