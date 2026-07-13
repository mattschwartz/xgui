return function(view, data)
    local updateModel = function(newData)
        if newData then
            local tagsText = ""
            for _, v in ipairs(newData.tags) do
                tagsText = tagsText .. v .. ", "
            end
            view:setModel({
                ability = newData,
                hasAbility = true,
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
        else
            view:setModel(nil)
        end
    end

    updateModel(data)

    view:registerEvent("onConfirmRemoveAbility", function(abilityRemoved)
        if view:getModel() and view:getModel().ability == abilityRemoved then
            view:setModel(nil)
        end
    end)

    return {
        onDataChanged = function(data)
            updateModel(data)
        end,

        onRemoveEntered = function(self)
            self:setTexture("gui_close_button_over.png")
        end,
        onRemoveClicked = function()
            if view:getModel().ability then
                view:broadcast("onTryRemoveAbility", view:getModel().ability)
            end
        end,
        onRemoveExited = function(self)
            self:setTexture("gui_close_button_up.png")
        end
    }
end
