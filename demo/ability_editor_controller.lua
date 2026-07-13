return function(view)
    local partyCreatures = GetParty().creatures
    local selectedCreature = partyCreatures[1]
    local abilityLibrary = GetGameManager().abilityLibrary
    local startOffset = 1
    local MAX_CELLS = 7 * 6

    local getSubLibrary = function(lib, start)
        local result = {}
        for i,ab in ipairs(lib) do
            if i >= start then
                result[#result + 1] = ab
            end
            if i >= start + MAX_CELLS then break end
        end
        return result
    end

    view:setModel({
        partyCreatures = partyCreatures,
        selectedCreature = selectedCreature,
        abilityLibrary = getSubLibrary(abilityLibrary, 1),
        heldAbility = nil,
        mouseFollow = {
            visible = false,
            sprite = nil
        },
        pageLeftButton = {
            buttonText = "<",
            clicked = function()
                startOffset = startOffset - MAX_CELLS
                if startOffset < 1 then startOffset = 1 end
                view:patch({ 
                    abilityLibrary = getSubLibrary(abilityLibrary, startOffset)
                })
            end
        },
        pageRightButton = {
            buttonText = ">",
            clicked = function()
                if startOffset + MAX_CELLS >= #abilityLibrary then return end
                
                startOffset = startOffset + MAX_CELLS
                if startOffset > #abilityLibrary then startOffset = #abilityLibrary end
                view:patch({ abilityLibrary = getSubLibrary(abilityLibrary, startOffset) })
            end
        }
    })

    view:registerEvent("changeSelectedCreature", function(newCreature)
        view:patch({
            selectedCreature = newCreature
        })
    end)

    view:registerEvent("onAbilityPickedUp", function(ability)
        if ability then
            view:patch({
                heldAbility = ability,
                isHolding = true,
                mouseFollow = {
                    visible = true,
                    sprite = ability.sprite
                }
            })
        else
            view:patch({
                isHolding = false,
                mouseFollow = {
                    visible = true,
                    sprite = ability.sprite
                }
            })
        end
    end)
    view:registerEvent("onAbilityDropped", function()
        view:patch({
            isHolding = false,
            mouseFollow = {
                visible = false
            }
        })
    end)

    view:registerEvent("onConfirmRemoveAbility", function(abilityRemoved)
        view:getModel().selectedCreature:unlearnAbility(abilityRemoved)
        view:patch({ nothing = {} })
    end)

    return {
    }
end
