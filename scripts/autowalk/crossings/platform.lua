-- Build test-only geometry above real water with normal collision and damage.
local util = require('openmw.util')
local world = require('openmw.world')
local ready = false
local landing = {}
local occupant
local approach
local interceptor
local movingField
local stationary = false
local t = 0
local wide = mode == 'detour' or mode == 'choice-lava'
local singleTile = wide or mode == 'late-detour'
local function row(cell, j, height)
    local width = wide and 7 or 2
    if mode == 'wider-field' or mode == 'steady-field' then width = 1 end
    for i = -width, width do
        if not singleTile or j ~= 9 or math.abs(i) > 2 then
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
        local distance = mode == 'swimmer' and 220 or 450
        if not stationary and readyToPlace and (occupant or (position - player.position):length() < distance) then
            if not occupant then
                -- As the map fills in, the channel can shift by more than
                -- a body width. Put the swimmer in the actual lane once.
                if mode == 'swimmer' then
                    approach = player.rotation * util.vector3(0, 1, 0)
                    local ahead = player.position + player.rotation * util.vector3(0, 150, 0)
                    position = util.vector3(ahead.x, ahead.y, position.z)
                end
                occupant = world.createObject('fargoth')
                occupant:teleport(player.cell, position)
            elseif occupant.cell then
                occupant:sendEvent('StartAIPackage', {type='Wander', distance=0, isRepeat=true})
                print('Crossing ' .. mode, occupant.position)
                stationary = true
            end
        end
        if intercept and stationary and not ready then
            -- Place a second body on the first sideways stroke, leaving
            -- the other side clear. Neither actor follows the player.
            local direction = player.rotation * util.vector3(0, 1, 0)
            -- Sliding past the first body can take the player straight
            -- to the dive. Looking down isn't a sideways stroke.
            if not interceptor and math.abs(direction.z) < 0.5 and (direction - approach):length() > 1.3 then
                local ahead = player.position + direction * 84
                interceptor = world.createObject('fargoth')
                interceptor:teleport(player.cell, util.vector3(ahead.x, ahead.y, position.z))
            elseif interceptor and interceptor.cell then
                interceptor:sendEvent('StartAIPackage', {type='Wander', distance=0, isRepeat=true})
                print('Crossing interception', interceptor.position)
                ready = true
            end
        end
        return
    end
    if ready then
        -- Replace the landing after the player has accepted a clear
        -- jump or drop. Keep its height within normal floor tolerance.
        if (mode == 'late-landing' or mode == 'late-gap-lava') and not stationary
            and player.position.y > -76120 then
            local gap = mode == 'late-gap-lava'
            local tile = world.createObject('in_lava_256')
            tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * (gap and 10.5 or 8), gap and 473 or 413))
            stationary = true
            print('Crossing landing changed', player.position)
        end
        -- Move the original tile over the expected stopping point.
        -- Its name, damage rate and reference all stay the same.
        if mode == 'moving-field' and movingField and not stationary and player.position.y > -76160 then
            movingField:teleport(player.cell, util.vector3(36100, -76400 + 62 * 14, 476))
            stationary = true
            print('Crossing field moved', player.position)
        end
        -- Slide the corner of the same tile farther across the path.
        -- Both the approach and the agreed exit stay clear.
        if mode == 'wider-field' and not stationary and player.position.y > -76160 then
            movingField:teleport(player.cell, util.vector3(36165, -76400 + 62 * 11, 476),
                util.transform.rotateZ(math.pi / 4))
            stationary = true
            print('Crossing field widened', player.position)
        end
        -- Replace an offered field while the player is still walking
        -- towards it. Approval for the old tile must not transfer.
        if mode == 'changed-field' and not stationary and player.position.y > -76160 then
            local tile = world.createObject('test_acid')
            tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * 11, 473))
            stationary = true
            print('Crossing field replaced', player.position)
        end
        -- A script adds damaging ground after a normal walk has begun.
        if mode == 'late-lava' and not stationary and player.position.y > -76120 then
            local tile = world.createObject('in_lava_256')
            tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * 12, 476))
            stationary = true
            print('Crossing field appeared', player.position)
        end
        -- Open a way around the same field or gap during the decision.
        if (mode == 'late-detour' or mode == 'late-gap') and not stationary
            and world.getPausedTags().a11y_crossing then
            for j = 0, 22 do
                for i = 3, 7 do
                    local box = world.createObject('crate_01')
                    box:teleport(player.cell, util.vector3(36100 + 62 * i, -76400 + 62 * j, 408))
                end
            end
            stationary = true
            print('Crossing detour opened', t)
        end
        -- Begin combat behind the player after the first decision.
        if mode == 'attack' and t > 5 and player.position.y > -76200 and not stationary then
            if not occupant then
                occupant = world.createObject('fargoth')
                occupant:teleport(player.cell, util.vector3(36100, -76330, 672))
            elseif occupant.cell == player.cell then
                occupant:sendEvent('StartAIPackage', {type='Combat', target=player})
                print('Crossing attack', player.position)
                stationary = true
            end
        end
        -- Slip into the water beside the approach, before takeoff.
        if mode == 'slip' and t > 5 and player.position.y > -76160 and not stationary then
            print('Crossing slip', player.position)
            player:teleport(player.cell, util.vector3(36500, -76160, -190))
            stationary = true
        end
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
    elseif mode == 'terraces' or mode == 'gap-drop' or mode == 'tall-terraces' then
        -- The middle deck is reachable but has no walk to the goal.
        -- Require a verified launch, a stable pause and a second decision.
        for j = 0, 22 do
            if mode == 'tall-terraces' then
                row(player.cell, j, j < 7 and 1720 or j < 15 and 1050 or 380)
            elseif mode == 'terraces' or j < 7 or j >= 9 then
                local upper = mode == 'terraces' and j < 7
                row(player.cell, j, upper and 960 or j < 15 and 670 or 380)
            end
        end
    elseif mode == 'gap-lava' then
        -- A standing jump reaches the first tile. The gap beyond
        -- the tile is too wide to continue to the destination.
        for j = 0, 6 do row(player.cell, j, 440) end
        local tile = world.createObject('in_lava_256')
        tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * 10.5, 472))
        for j = 18, 22 do row(player.cell, j, 440) end
    elseif mode == 'gap' or mode == 'late-gap' or mode == 'late-gap-lava' or mode == 'broken' then
        for j = 0, 22 do
            if j < 7 or j >= (mode == 'broken' and 17 or 9) then row(player.cell, j, 440) end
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
    elseif mode == 'drop' or mode == 'high' or mode == 'collapse' or mode == 'isolated'
        or mode == 'slip' or mode == 'attack' or mode == 'late-landing' then
        local top = (mode == 'high' or mode == 'isolated') and 1470 or 670
        for j = 0, 22 do
            if mode ~= 'isolated' or j < 13 or j > 19 then row(player.cell, j, j < 7 and top or 380) end
        end
    elseif mode == 'wider-field' or mode == 'steady-field' then
        for j = 0, 22 do row(player.cell, j, 440) end
        movingField = world.createObject('in_lava_256')
        movingField:teleport(player.cell, util.vector3(36195, -76400 + 62 * 11, 476),
            util.transform.rotateZ(math.pi / 4))
    elseif mode == 'late-lava' or mode == 'moving-field' then
        for j = 0, 22 do row(player.cell, j, 440) end
        if mode == 'moving-field' then
            movingField = world.createObject('in_lava_256')
            movingField:teleport(player.cell, util.vector3(36100, -76400 + 62 * 11, 476))
        end
    elseif mode == 'acid' or mode == 'adjoining' or mode == 'changed-field' or mode == 'acid-start' then
        local mixed = mode == 'adjoining'
        local acid = mode == 'acid-start' and 3 or mode == 'acid' and 9 or 11
        for j = 0, 22 do
            if j < (mixed and 6 or acid - 1) or j > acid + 1 then row(player.cell, j, 440) end
        end
        if mixed then
            local tile = world.createObject('in_lava_256')
            tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * 7, 472))
        end
        local tile = world.createObject(mode == 'changed-field' and 'in_lava_256' or 'test_acid')
        tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * acid, 472))
    elseif mode == 'lava-landing' or mode == 'lava-end' then
        -- No dry exit. The separate cases either drop onto the field or
        -- approach it on foot at the same elevation.
        local drop = mode == 'lava-landing'
        local field = drop and 8 or 20
        for j = 0, field - 2 do row(player.cell, j, drop and 670 or 440) end
        local tile = world.createObject('in_lava_256')
        tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * field, drop and 412 or 472))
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
    elseif mode == 'lava' or mode == 'lava-contact' or singleTile then
        for j = 0, 22 do
            local clearance = mode == 'lava-contact' and 1 or 0
            if singleTile or (math.abs(j - 7) > clearance and math.abs(j - 16) > clearance) then
                row(player.cell, j, 440)
            end
        end
        for _, j in ipairs(singleTile and {9} or {7, 16}) do
            local tile = world.createObject('in_lava_256')
            local height = mode == 'choice-lava' and 476 or mode == 'lava-contact' and 472 or 470
            tile:teleport(player.cell, util.vector3(36100, -76400 + 62 * j, height))
        end
    end
end}}
