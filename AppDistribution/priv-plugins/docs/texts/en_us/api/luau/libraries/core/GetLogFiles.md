```luau
core.GetLogFiles(): { { Name: string, Size: number, Modified: number, Current: boolean } }
```

# Description
Lists the log files in the `logs` folder, newest first. noobWarrior starts a new one every time it launches.

`Modified` is when the file was last written, in Unix seconds. `Current` is true for the file this session is writing to.
