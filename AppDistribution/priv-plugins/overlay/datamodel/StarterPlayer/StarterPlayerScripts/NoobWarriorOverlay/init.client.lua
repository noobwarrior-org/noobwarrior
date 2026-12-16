-- ////////////////////////////////////////////////////////////////////////////////
-- noobWarrior
-- Plugin: Overlay
-- File: init.client.lua
-- Description: Checks the session and starts the in-game console.
-- Started by: Hattozo
-- Started on: 8/16/2026
-- ////////////////////////////////////////////////////////////////////////////////
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local Players = game:GetService("Players")
local Common = require(script.Common)

local Player = Players.LocalPlayer
local PlayerGui = Player:WaitForChild("PlayerGui")

local remoteFolder = ReplicatedStorage:WaitForChild("NoobWarriorOverlay", 15)
if not remoteFolder then
	return
end

local remotes = {
	GetSessionInfo = remoteFolder:WaitForChild("GetSessionInfo"),
	RunAdminCommand = remoteFolder:WaitForChild("RunAdminCommand"),
	RunHostCommand = remoteFolder:WaitForChild("RunHostCommand"),
	GetLogHistory = remoteFolder:WaitForChild("GetLogHistory"),
	LogStream = remoteFolder:WaitForChild("LogStream"),
}

local okSession, session = pcall(remotes.GetSessionInfo.InvokeServer, remotes.GetSessionInfo)
if not okSession or type(session) ~= "table" or not session.Authorized then
	return
end

local caps = session.Capabilities or {}
local prefs = session.Prefs or {}

local Console = require(script.Console)
Console.Start(remotes, {
	HasShell = caps.HostShell == true,
	ToggleKey = prefs.ToggleKey,
})
local SpawnMenu = require(script.SpawnMenu)
SpawnMenu.Start()