local InsertService = game:GetService("InsertService")

return {
    Name = "give",
    Aliases = {},
    Usage = "give [player] <assetId>",
    Description = "Give a Gear/Tool asset to player(s)",
    Capability = "Spawn",
    Run = function(context, args)
        local targetArg, idArg = args[1], args[2]
        if not idArg then
            targetArg, idArg = "me", args[1]
        end
        local assetId = tonumber(idArg)
        if not assetId then
            return false, "Usage: give [player] <assetId>"
        end
        local targets = context:ResolveTargets(targetArg)
        local ok, loaded = pcall(InsertService.LoadAsset, InsertService, assetId)
        if not ok or not loaded then
            return false, "Failed to load asset " .. tostring(assetId) .. ": " .. tostring(loaded)
        end
        local count = 0
        for _, p in ipairs(targets) do
            local bp = p:FindFirstChildOfClass("Backpack")
            if bp then
                for _, child in ipairs(loaded:GetChildren()) do
                    if child:IsA("Tool") or child:IsA("HopperBin") then
                        child:Clone().Parent = bp
                        count = count + 1
                    end
                end
            end
        end
        loaded:Destroy()
        if count == 0 then
            return false, "Asset " .. tostring(assetId) .. " did not contain a Tool."
        end
        return true, "Gave asset " .. tostring(assetId) .. " to " .. tostring(#targets) .. " player(s)."
    end,
}
