return {
    Name = "sandbox",
    Aliases = { },
    Usage = "sandbox",
    Description = "THIS IS A TESTING CAPABILITY OF THE ADMIN SYSTEM",
    Capability = "Console",
    Run = function(context, args)
        return true, "THIS IS A TEST"
    end
}
