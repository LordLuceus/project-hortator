local world = require('openmw.world')
local types = require('openmw.types')
local locks = types.Lockable
local elapsed, door, initialYaw, removed, opened = 0

local function setup(player)
    local bank = case == 'bank' or case == 'keyless'
    local x, y = bank and 2948 or 354, bank and 3002 or 8910
    for _, obj in ipairs(player.cell:getAll(types.Door)) do
        if math.abs(obj.position.x - x) < 1 and math.abs(obj.position.y - y) < 1 then
            door = obj
        end
    end
    assert(door and locks.isLocked(door))
    initialYaw = door.rotation:getYaw()
    if not bank then
        for _, obj in ipairs(player.cell:getAll(types.NPC)) do
            if obj.recordId:lower() == 'lev_bg_oe_3_varadrin' then obj.enabled = true end
        end
    end
    if case == 'veto' then
        require('openmw.interfaces').Activation.addHandlerForObject(door, function()
            print('MW48 veto')
            return false
        end)
    elseif case == 'unlocked' then
        locks.unlock(door)
    end
    if case == 'bank' then locks.setKeyRecord(door, 'tr_m3_ebontower2prisonkey') end
    if case == 'trap' then locks.setTrapSpell(door, 'fire bite') end
    if case ~= 'none' and case ~= 'keyless' and case ~= 'unlocked' then
        local key = case == 'wrong' and 'tr_m3_ebontower1prisonkey' or locks.getKeyRecord(door).id
        world.createObject(key, 1):moveInto(player)
    end
    print('MW48 ready ' .. door.id, door.position)
end

return { engineHandlers = { onUpdate = function(dt)
    elapsed = elapsed + dt
    local player = world.players[1]
    if not player or not player.cell or elapsed < 1 then return end
    if not door then setup(player) end
    if case == 'removed' and not removed and elapsed > 5 and player.position.y > 8310 then
        types.Actor.inventory(player):find(locks.getKeyRecord(door).id):remove()
        removed = true
        print('MW48 removed')
    end
    if not opened and not locks.isLocked(door) and math.abs(door.rotation:getYaw() - initialYaw) > 0.1 then
        print('MW48 opened')
        opened = true
    end
end } }
