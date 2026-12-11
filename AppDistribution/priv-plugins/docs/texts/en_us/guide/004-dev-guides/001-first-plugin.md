# Making your first plugin
As you may know, noobWarrior features a sophisticated plugins system that can extend the functionality of the program. This tutorial tells you how to make a plugin.

## Prerequisites (to make any plugin)
- Knowing how to use a computer
- Knowing how to operate a file manager
- Knowledge of Luau (or Lua)
- Some knowledge of noobWarrior's scripting APIs

## Prerequisites (specific to this tutorial)
- How to operate a terminal
- A basic understanding of HTTP
- Some knowledge of Roblox scripting API's

## So, what are we making?
We're making a plugin that does three things:
- Registers a command for consoles that allows admins to toggle text-to-speech
- Adds a HTTP endpoint to the Server Emulator that sends a generated text-to-speech audio file when requested
- Adds a script containing a .Chatted event to every game server you host, which requests that HTTP endpoint when a player talks.

Yes, we're making a text-to-speech plugin so that your character makes noise when you send something in chat. Isn't that awesome?