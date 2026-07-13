return function(view, data)
    view:setModel({
        modalVisible = false,
        abilityToRemove = nil,
        confirmButtonProps = { 
            buttonText = "Yes",
            clicked = function()
                view:broadcast("onConfirmRemoveAbility", view:getModel().abilityToRemove)
                view:patch({ modalVisible = false })
            end
        },
        denyButtonProps = { 
            buttonText = "Cancel",
            clicked = function()
                view:patch({ modalVisible = false })
            end
        }
    })
    view:registerEvent("onTryRemoveAbility", function(abilityToRemove)
        local body = nil
        if abilityToRemove.biogram then
            body = "Removing " .. abilityToRemove.name .. " will return its biogram, " .. abilityToRemove.biogram.name .. ", to storage as well. Do you wish to continue?"
        else    
            body = "Do you wish to remove " .. abilityToRemove.name .. "?"
        end
        view:patch({ 
            modalVisible = true,
            abilityToRemove = abilityToRemove,
            body = body
        })
    end)
    return {
    }
end
