```luau
core.ReadLogFile(name: string, offset: number, length: number): (string?, number, number)
```

# Description
Reads part of a log file. Returns the text, the file's size in bytes, and the byte offset the text starts at. Returns `nil` if there is no log file with that name.

A negative `offset` counts back from the end, so `-4096` reads the last 4 KB. The text can start or end partway through a line.

# Arguments
1. `name: string`: a `Name` from [GetLogFiles](/api/luau/libraries/core/GetLogFiles). Anything that isn't a bare `.log` file name in the `logs` folder is refused.
2. `offset: number`: where to start reading, in bytes.
3. `length: number`: how many bytes to read, up to 1 MB.
