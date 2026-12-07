```luau
render.GetBackend(): string
```

# Description
Describes the backend the renderer uses, such as `"opengl (NVIDIA GeForce RTX 2070, 3.3.0)"` or `"software (8 threads)"`. It says `"not started"` until something has been rendered. `render.backend` in the registry chooses it.
