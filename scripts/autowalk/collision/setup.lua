local util = require('openmw.util')
local world = require('openmw.world')
local Actor = require('openmw.types').Actor
local t = 0
local done = false
local crate
local companion
local following = false
local deckReady = false

-- A real collision surface over deep water. Both versions have the
-- same stepped approach. Only the longer one supports the full runout.
local function deckRow(cell, row, rise, sideRise)
    for i = -2, 2 do
        local box = world.createObject('crate_01')
        local height = i ~= 0 and sideRise or rise
        box:teleport(cell, util.vector3(36100 + 62 * i, -75900 + 62 * row, 168 + height))
    end
end

return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    local player = world.players[1]
    if lastRow and player and player.cell then
        if not deckReady and t >= 0.4 then
            for row = 0, lastRow do
                deckRow(player.cell, row, row < 7 and 0 or row == 7 and 24 or 52)
            end
            deckReady = true
        elseif deckReady and t >= 5.04 then
            -- A glancing approach at a crate seam can clear the lip
            -- on foot. Keep the centre unchanged and raise the sides
            -- just enough to rule out the detour.
            deckRow(player.cell, 6, 37, 40)
            print('Collision raised step', lastRow)
            lastRow = nil
        end
    end
    -- Rotate in place during the reverse so the previous heading and
    -- the intended takeoff direction are measurably different.
    if turnOnDeck and deckReady and not lastRow and player.position.y < -75748 then
        player:teleport(player.cell, player.position, util.transform.rotateZ(0.26))
        print('Collision turned on deck', player.position)
        turnOnDeck = false
    end
    -- Cover the centre of a painted road tile before the first path query.
    if blockRoad and t >= 2.25 and player and player.cell then
        for i = -1, 1 do
            for j = -1, 1 do
                local box = world.createObject('crate_01')
                box:teleport(player.cell, util.vector3(256 + 62 * i, -64256 + 62 * j, 295))
            end
        end
        blockRoad = false
    end
    -- Force water entry during a dry walk without restarting or changing its destination.
    if waterEntry and t >= 5.25 and player and player.cell then
        local position = util.vector3(waterEntry[1], waterEntry[2], waterEntry[3])
        player:teleport(player.cell, position)
        print('Collision water entry', position)
        waterEntry = nil
    end
    if obstacle and not crate and t >= 5.05 and player and player.cell then
        local position = util.vector3(obstacle[1], obstacle[2], obstacle[3])
        -- Face a single crate squarely across the approach. At high speed
        -- a glancing contact can slide past without triggering recovery.
        local approach = position - player.position
        local yaw = width == 0 and math.atan2(approach.x, approach.y) or 0
        for i = -width, width do
            crate = world.createObject('crate_01')
            crate:teleport(player.cell, position + util.vector3(0, i * 70, 32), util.transform.rotateZ(yaw))
        end
        print('Collision obstruction', position)
    end
    if follower and not following and t >= 2.5 and player and player.cell then
        if not companion then
            companion = world.createObject(follower)
            companion:teleport(player.cell, player.position + util.vector3(64, 0, 0))
        elseif t >= 3 and companion.cell == player.cell then
            companion:sendEvent('StartAIPackage', {type='Follow', target=player})
            following = true
        end
    end
    if done or t < 0.2 or not player or not player.cell then return end
    done = true
    -- Reproduce the MW-19 carried weight with inert ballast in the fresh test game.
    local tenths = math.floor((244.3 - Actor.getEncumbrance(player)) * 10 + 0.5)
    if tenths > 0 then world.createObject('ingred_muck_01', tenths):moveInto(player) end
end}}
