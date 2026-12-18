SMAA (Enhanced Subpixel Morphological Antialiasing) by Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez.
Source: https://github.com/iryoku/smaa, MIT licence (the licence text is at the top of each file here).

- `SMAA.hlsl`: the reference shader. The build script wraps it in GLSL (`SMAA_GLSL_4`) and compiles it to SPIR-V.
- `AreaTex.h`, `SearchTex.h`: the two lookup tables the blend-weight pass reads, uploaded once as small textures.
