-- Build test-only geometry above real water with normal collision and damage.
local util = require('openmw.util')
local world = require('openmw.world')
local ready = false
local landing = {}
local occupant
local stationary = false
local t = 0
local function row(cell, j, height)
    local width = mode == 'detour' and 7 or 2
    for i = -width, width do
        if mode ~= 'detour' or j ~= 9 or math.abs(i) > 2 then
            local box = world.createObject('crate_01')
            box:teleport(cell, util.vector3(36100 + 62 * i, -76400 + 62 * j, height - 32))
            if mode == 'collapse' and j >= 7 then table.insert(landing, box) end
        end
    end
end
return {engineHandlers = {onUpdate = function(dt)
    t = t + dt
    local player = world.players[1]
    if not player or not player.cell or t < 0.4 then return end
    if mode == 'swimmer' or mode == 'bystander' then
        local position = util.vector3(x, y, z or -121)
        local readyToPlace = mode == 'bystander' or player.position.z < -110
        if not stationary and readyToPlace and (position - player.position):length() < 450 then
            if not occupant then
                occupant = world.createObject('fargoth')
                occupant:teleport(player.cell, position)
            elseif occupant.cell then
                occupant:sendEvent('StartAIPackage', {type='Wander', distance=0, isRepeat=true})
                print('Crossing ' .. mode, occupant.position)
                stationary = true
            end
        end
        return
    end
    if ready then
        -- Put a stationary NPC across the walk after planning. Only one
        -- side has room for a detour near the outside edge of the deck.
        if (mode == 'actor' or mode == 'actor-side') and t >= 5.05 and not stationary then
            if not occupant then
                occupant = world.createObject('fargoth')
                local x = mode == 'actor-side' and 36162 or 36100
                occupant:teleport(player.cell, util.vector3(x, -75780, 442))
            elseif occupant.cell == player.cell then
                occupant:sendEvent('StartAIPackage', {type='Wander', distance=0, isRepeat=true})
                print('Crossing actor', occupant.position)
                stationary = true
            end
        end
        -- The player has confirmed and started the approach. Remove the
        -- landing before they step off the lip.
        local approaching = mode == 'side-collapse' and player.position.x > 36140
            or mode == 'collapse' and player.position.y > -76140
        if #landing > 0 and t > 5 and approaching then
            for _, box in ipairs(landing) do box:remove(1) end
            landing = {}
            print('Crossing landing removed', player.position)
        end
        return
    end
    if mode == 'obstruct' or mode == 'seal' then
        -- Wait for the actual offer. Loading a detour can take longer
        -- than the old delay and the planner would see the crates up front.
        if not world.getPausedTags().a11y_crossing then return end
        if mode == 'seal' then
            -- Close the door approach below both ledges. The first
            -- landing and the walk to the second lip are unchanged.
            for i = -2, 2 do
                for j = -2, 2 do
                    for k = 0, 3 do
                        local box = world.createObject('crate_01')
                        box:teleport(player.cell, util.vector3(-83380 + 62 * i, -220161 + 62 * j, 3380 + 62 * k))
                    end
                end
            end
        else
            for i = -3, 3 do
                for j = -2, 1 do
                    local box = world.createObject('crate_01')
                    box:teleport(player.cell, util.vector3(36400, -73567 + 62 * i, 62 * j))
                end
            end
        end
        print('Crossing obstructed', t)
        ready = true
        return
    end
    ready = true
    if mode == 'pier' or mode == 'roof' then
        -- A low bridge over the channel, or a wider deck above a dive.
        local x, y = 36400, -73567
        local w, h = 1, 3
        if mode == 'roof' then
            x, y = 36100, -75470
            w, h = 8, 8
        end
        for i = -w, w do
            for j = -h, h do
                local box = world.createObject('crate_01')
                box:teleport(player.cell, util.vector3(x + 62 * i, y + 62 * j, height))
            end
        end
        print('Crossing pier', height)
    elseif mode == 'actor' or mode == 'actor-side' then
        for j = 0, 22 do row(player.cell, j, 440) end
    elseif mode == 'dive' then
        for j = 0, 7 do row(player.cell, j, 750) end
    elseif mode == 'high-water' or mode == 'high-shelf' then
        -- A clear swim channel can have a stone shelf high above it,
        -- beyond the first downward probe at the lip of a balcony.
        for j = 0, 6 do
            row(player.cell, j, 3520)
            for i = -3, 3 do
                if math.abs(i) == 3 or j == 0 then
                    for k = 1, 4 do
                        local box = world.createObject('crate_01')
                        box:teleport(player.cell, util.vector3(36100 + 62 * i, -76400 + 62 * j, 3488 + 62 * k))
                    end
                end
            end
        end
        if mode == 'high-shelf' then
            for j = 8, 11 do
                for i = -5, 5 do
                    local box = world.createObject('crate_01')
                    box:teleport(player.cell, util.vector3(36100 + 62 * i, -76400 + 62 * j, 450))
                end
            end
        end
    elseif mode == 'terrace-dive' or mode == 'rail-dive' or mode == 'rail-blocked' then
        -- Only the dock is accessible from the upper deck. The walls
        -- rule out a single plunge off the sides or off the back.
        for j = 0, 15 do
            row(player.cell, j, j < 7 and 960 or 670)
        end
        if mode ~= 'terrace-dive' then
            -- Vary only the height of the raised sill at the same drop.
            for k = 1, mode == 'rail-dive' and 1 or 4 do
                row(player.cell, 6, 960 + 62 * k)
            end
        end
        for j = 0, 7 do
            for i = -3, 3 do
                if math.abs(i) == 3 or j == 0 then
                    for k = 1, 4 do
                        local box = world.createObject('crate_01')
                        box:teleport(player.cell, util.vector3(36100 + 62 * i, -76400 + 62 * j, 928 + 62 * k))
                    end
                end
            end
        end
    elseif mode == 'terraces' or mode == 'gap-drop' then
        -- The middle deck is reachable but has no walk to the goal.
        -- Require a verified launch, a stable pause and a second decision.
        for j = 0, 22 do
            if mode == 'terraces' or j < 7 or j >= 9 then
                local upper = mode == 'terraces' and j < 7
                row(player.cell, j, upper and 960 or j < 15 and 670 or 380)
            end
        end
    elseif mode == 'gap' or mode == 'broken' then
        for j = 0, 22 do
            if j < 7 or j >= (mode == 'gap' and 9 or 17) then row(player.cell, j, 440) end
        end
    elseif mode == 'side' or mode == 'far-side' or mode == 'side-collapse' or mode == 'side-isolated' then
        -- The gap straight ahead is too wide. The only route descends
        -- sideways and follows a lower walkway back to the destination.
        -- Extend only the upper walkway for the distant start. There
        -- is no safe landing beside the first part of the approach.
        local first = mode == 'far-side' and -14 or 0
        for j = first, 22 do
            if j < 7 or j >= 15 then row(player.cell, j, j < 7 and 670 or 380) end
            if j >= 0 and (mode ~= 'side-isolated' or j < 7) then
                for i = 3, 8 do
                    local box = world.createObject('crate_01')
                    box:teleport(player.cell, util.vector3(36100 + 62 * i, -76400 + 62 * j, 348))
                    if mode == 'side-collapse' then table.insert(landing, box) end
                end
            end
        end
    elseif mode == 'drop' or mode == 'high' or mode == 'collapse' then
        local top = mode == 'high' and 1470 or 670
        for j = 0, 22 do row(player.cell, j, j < 7 and top or 380) end
    elseif mode == 'lava-drop' or mode == 'drop-lava' then
        local field = mode == 'lava-drop' and 7 or 16
        local lip = mode == 'lava-drop' and 15 or 7
        for j = 0, 22 do
            local height = j < lip and 670 or 380
            if j == field then
                local tile = world.createObject('in_lava_256')
                tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * j, height + 30))
            else
                row(player.cell, j, height)
            end
        end
    elseif mode == 'edge-lava' or mode == 'floor-trap' then
        -- A dry centre line with the edge of a damaging tile under
        -- the right foot. Leave a clear route to the left.
        for j = 0, 22 do row(player.cell, j, 440) end
        local trap = mode == 'floor-trap'
        local tile = world.createObject(trap and 'test_floor_trap' or 'in_lava_256')
        tile:teleport(player.cell, util.vector3(36237, -76400 + 62 * 10, 476))
    elseif mode == 'lava' or mode == 'lava-contact' or mode == 'detour' then
        for j = 0, 22 do
            local clearance = mode == 'lava-contact' and 1 or 0
            if mode == 'detour' or (math.abs(j - 7) > clearance and math.abs(j - 16) > clearance) then
                row(player.cell, j, 440)
            end
        end
        for _, j in ipairs(mode == 'detour' and {9} or {7, 16}) do
            local tile = world.createObject('in_lava_256')
            tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * j, mode == 'lava-contact' and 472 or 470))
        end
    end
end}}
