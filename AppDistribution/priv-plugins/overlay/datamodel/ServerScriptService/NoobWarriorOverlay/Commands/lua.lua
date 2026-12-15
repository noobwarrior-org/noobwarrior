return {
    Name = "lua",
    Aliases = { "s", "run" },
    Usage = "lua <code>",
    Description = "Execute Luau code on the server",
    Capability = "Lua",
    Run = function(context)
        local rawRest = context.RawArgs
        if not rawRest or rawRest == "" then
            return false, "Usage: lua <code>"
        end
        local fn, err = loadstring("return " .. rawRest, "=overlay")
        if not fn then
            fn, err = loadstring(rawRest, "=overlay")
        end
        if not fn then
            return false, "Compile error: " .. tostring(err)
        end
        local results = { pcall(fn) }
        local ok = table.remove(results, 1)
        if not ok then
            return false, "Runtime error: " .. tostring(results[1])
        end
        if #results == 0 then
            return true, "Executed."
        end
        local out = {}
        for i = 1, #results do
            out[i] = tostring(results[i])
        end
        return true, table.concat(out, "\t")
    end,
}
