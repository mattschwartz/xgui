return function(view, ability)
    local model = {
        isFocused = false,
        abilityPtr = ability,
        ability = ability and {
            name = ability.name,
            description = ability.description,
            sprite = ability.sprite,
            tagsText = "Nothing to see here"
        },
        hovered = false
    }

    if view:getModel() and view:getModel().hovered then model.hovered = true end
    
    view:setModel(model)
    return {
        focused = function(self)
            if self:getData().ability then
                view:patch({ isFocused = true })
                view:broadcast("onAbilityPickedUp", view:getModel().abilityPtr)
            end
        end,
        blurred = function(self)
            if self:getData().ability then
                view:patch({ isFocused = false })
            end
            view:broadcast("onAbilityDropped")
        end,
        entered = function(self)
            if self:getData().ability then
                view:patch({
                    hovered = true
                })
            end
        end,
        exited = function(self)
            if self:getData().ability then
                view:patch({
                    hovered = false
                })
            end
        end
    }
end
