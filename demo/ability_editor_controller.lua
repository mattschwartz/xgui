return function(view)
    local partyCreatures = GetParty().creatures
    local selectedCreature = partyCreatures[1]

    view:setModel({
        selectedCreature = selectedCreature,
        abilityLibrary = GetGameManager().abilityLibrary
    })
    return {}
end 