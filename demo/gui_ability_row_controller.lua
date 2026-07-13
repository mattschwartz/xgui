return function(view, data)
    local recentlyDropped = false
    
    local updateModel = function(newData)
        
        
        if newData then
            local tagsText = ""
            for _, v in ipairs(newData.tags) do
                tagsText = tagsText .. v .. ", "
            end
            local biogramSprite = nil
            if newData.biogram then
                biogramSprite = newData.biogram.sprite
            end
            view:setModel({
                ability = newData,
                abilityName = newData.name,
                abilitySprite = newData.sprite,
                biogramSprite = biogramSprite,
                hasBiogram = biogramSprite ~= nil,
                hasAbility = true,
                hovered = false,
                tooltipData = {
                    name = newData.name,
                    description = newData.description,
                    tagsText = tagsText
                },
                removeTooltipData = {
                    title = "Remove ability",
                    body = "Click to remove " .. newData.name
                }
            })
        elseif view:getModel() then
            view:setModel({
                ability = nil,
                learningText = view:getModel().learningText,
                isLearning = view:getModel().isLearning,
            })
        else
            view:setModel({
                ability = nil,
                learningText = "",
                isLearning = false,
            })
        end
    end

    updateModel(data)

    view:registerEvent("onAbilityPickedUp", function(ability)
        if ability then
            view:patch({
                learningText = "Click to learn " .. ability.name,
                isLearning = true
            })
        else
            view:patch({
                learningText = "",
                isLearning = false
            })
        end
    end)
    view:registerEvent("onAbilityDropped", function()
        recentlyDropped = true
        view:patch({ learningText = "", isLearning = false })
    end)

    return {
        onDataChanged = function(data)
            updateModel(data)
        end,

        rowClicked = function()
            local hasAbility = view:getModel() and view:getModel().ability
            if recentlyDropped then
                if not hasAbility then
                    local abilityToLearn = view:getScope("$editor").heldAbility
                    view:getScope("$editor").selectedCreature:learnAbility(abilityToLearn)
                end
                recentlyDropped = false
            elseif hasAbility then
                view:broadcast("onTryRemoveAbility", view:getModel().ability)
            end
        end,

        rowEntered = function()
            if view:getModel() and view:getModel().ability then
                if view:getScope("$editor").isHolding then
                    return
                end
                view:patch({
                    abilityName = "Click to remove " .. view:getModel().ability.name,
                    abilitySprite = "gui_close_button_over.png",
                    hovered = true
                })
            elseif view:getScope("$editor").isHolding then
                view:patch({
                    learningText = "Click to learn " .. view:getScope("$editor").heldAbility.name,
                    isLearning = true,
                })
            end
        end,

        rowExited = function()
            if view:getModel() and view:getModel().ability then
                view:patch({
                    abilityName = view:getModel().ability.name,
                    abilitySprite = view:getModel().ability.sprite, 
                    hovered = false
                })
            end
        end
    }
end
