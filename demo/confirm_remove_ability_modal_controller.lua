return function(view, data)
    view:setModel({
        modalVisible = false,
        abilityToRemove = nil,
        confirmButtonProps = { 
            buttonText = "Confirm",
            clicked = function()
                view:broadcast("onConfirmRemoveAbility", view:getModel().abilityToRemove)
                view:patch({ modalVisible = false })
            end
        },
        denyButtonProps = { 
            buttonText = "Deny",
            clicked = function()
                view:patch({ modalVisible = false })
            end
        }
    })
    view:registerEvent("onTryRemoveAbility", function(abilityToRemove)
        view:patch({ 
            modalVisible = true,
            abilityToRemove = abilityToRemove,
            name = abilityToRemove.name
        })
    end)
    return {
    }
end
