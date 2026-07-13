return function(view, creature)
    local default = {
        backgroundTexture = "gui_tab.png",
        textColor = {178, 178, 178, 255}
    }

    if creature then
        local selected = false
        local backgroundTexture = default.backgroundTexture
        if creature == view:getScope("$editor").selectedCreature then
            selected = true
            backgroundTexture = "gui_tab_highlighted.png"
        end
        view:setModel({
            visible = true,
            selected = selected,
            data = creature,
            name = creature.name,
            sprite = creature.sprite,
            backgroundTexture = backgroundTexture,
            textColor = default.textColor
        })
    else
        view:setModel({ visible = false })
    end

    view:registerEvent("changeSelectedCreature", function(newCreature)
        if view:getModel() and view:getModel().data == newCreature then
            view:patch({
                selected = true,
                backgroundTexture = "gui_tab_highlighted.png"
            })
        else
            view:patch({
                selected = false,
                backgroundTexture = "gui_tab.png"
            })
        end
    end)

    return {
        clicked = function()
            if view:getModel() then
                view:broadcast("changeSelectedCreature", creature)
            end
        end,
        entered = function(self)
            if view:getModel() then
                view:patch({
                    backgroundTexture = "gui_tab_highlighted.png",
                    textColor = {255, 255, 0, 255}
                })
            end
        end,
        exited = function(self)
            if view:getModel() then
                if view:getModel().selected then
                    view:patch({
                        textColor = default.textColor
                    })
                else
                    view:patch({
                        backgroundTexture = default.backgroundTexture,
                        textColor = default.textColor
                    })
                end
            end
        end
    }
end
