return function(view, model)
    local tagsText = ""
    for _, v in ipairs(model.tags) do
        tagsText = tagsText .. v .. ", "
    end
    view:setModel({
        ability = model,
        tooltipData = {
            name = model.name,
            description = model.description,
            tagsText = tagsText
        }
    })
    return {
        clicked = function(self, mouse)
            print("Ability " .. self.data.aility.name .. " row clicked")
        end
    }
end
