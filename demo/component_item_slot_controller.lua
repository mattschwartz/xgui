return function(view, ability)
    local getTagsText = function(ab)
        local tagsText = ""
        for _, v in ipairs(ab.tags) do
            tagsText = tagsText .. v .. ", "
        end
        return tagsText
    end

    local model = {
        isFocused = false,
        abilityPtr = ability,
        hasAbility = ability and true,
        ability = ability and {
            name = ability.name,
            description = ability.description,
            sprite = ability.sprite,
            tagsText = getTagsText(ability)
        },
        hovered = false
    }

    view:setModel(model)

    return {
        onDataChanged = function(ability)
            if ability then
                view:patch({
                    abilityPtr = ability,
                    hasAbility = true,
                    ability = ability and {
                        name = ability.name,
                        description = ability.description,
                        sprite = ability.sprite,
                        tagsText = getTagsText(ability)
                    }
                })
            else
                view:patch({
                    abilityPtr = false,
                    hasAbility = false,
                    ability = {}
                })
            end
        end,
        focused = function(self)
            if self:getData().hasAbility then
                view:patch({ isFocused = true })
                view:broadcast("onAbilityPickedUp", view:getModel().abilityPtr)
            end
        end,
        blurred = function(self)
            if self:getData().hasAbility then
                view:patch({ isFocused = false })
            end
            view:broadcast("onAbilityDropped")
        end,
        entered = function(self)
            if self:getData().hasAbility then
                view:patch({
                    hovered = true
                })
            end
        end,
        exited = function(self)
            if self:getData().hasAbility then
                view:patch({
                    hovered = false
                })
            end
        end
    }
end
