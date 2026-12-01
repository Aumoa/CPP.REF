# SMAA

Vendored from [iryoku/smaa](https://github.com/iryoku/smaa) at
`71c806a838bdd7d517df19192a20f0c61b3ca29d` (SMAA 2.8).
`SMAA.hlsl`, `AreaTex.h`, `SearchTex.h` and `LICENSE.txt` are unmodified upstream files.

RenderCore uses the upstream custom shading-language interface to bind engine
textures and samplers. The adapter selects SMAA 1x / High, converts scene samples
to non-linear color for color-edge detection, and blends the final scene in
linear light. Area and search lookup bytes are expanded to RGBA8 at upload.
There is no temporal accumulation, motion-vector input or jitter.
