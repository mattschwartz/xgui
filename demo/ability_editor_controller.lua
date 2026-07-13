return function(view)
    local partyCreatures = GetParty().creatures
    local selectedCreature = partyCreatures[1]

    view:setModel({
        partyCreatures = partyCreatures,
        selectedCreature = selectedCreature,
        abilityLibrary = GetGameManager().abilityLibrary,
        mouseFollow = {
            visible = false,
            sprite = nil
        }
    })

    view:registerEvent("changeSelectedCreature", function(newCreature)
        view:patch({
            selectedCreature = newCreature
        })
    end)

    view:registerEvent("onAbilityPickedUp", function(ability)
        if not ability then return end
        view:patch({
            mouseFollow = {
                visible = true,
                sprite = ability.sprite
            }
        })
    end)
    view:registerEvent("onAbilityDropped", function()
        view:patch({
            mouseFollow = { visible = false }
        })
    end)
    
    return {
        clicked = function()
            print("did it worked?")
            view:patch({
                selectedCreature = partyCreatures[2]
            })

            print("It is now: " .. view:getModel().selectedCreature.name)
        end,
        onPartySelectionClicked = function(self, mouse)
            -- patch will merge this data with the current model
            -- overriding keys
            view:patch({
                -- backend notices selectedCreature points to userdata
                -- and busts just that one entry in the cache
                -- then cascades to children
                -- cause view scope is inherited, but the view is not
                -- itself cloned... right? maybe fine.. check
                selectedCreature = self:getData()
            })
        end
    }
end 
