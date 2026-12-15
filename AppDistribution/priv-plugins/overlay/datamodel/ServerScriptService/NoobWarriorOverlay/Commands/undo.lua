return {
    Name = "undo",
    Aliases = {},
    Usage = "undo",
    Description = "Undo your last spawn or tool action",
    Capability = "Spawn",
    Run = function(context)
        return context:PerformUndo()
    end,
}
