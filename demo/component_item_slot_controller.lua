return function(view, model)
    model = {
        ability = model,
        hovered = false
    }
    view:setModel(model)
    return {
        entered = function()
            if view:getModel().ability then
                view:getModel().hovered = true
            end
        end,
        exited = function()
            view:getModel().hovered = false
        end
    }
end
