# Patches

Every change FH1-nx makes to third-party code it vendors, as a diff against the copy it was taken from. The changed
files are in the repository as they are, so it builds without applying anything; the patches show exactly what
changed.

| Patch | Base | What it changes |
|---|---|---|
| `reblue-xenosrecomp-sa2-nx-1.0.3.1.patch` | `app/thirdparty/reblue-XenosRecomp` of [sa2-nx](https://github.com/ChanseyIsTheBest/sa2-nx) 1.0.3.1 (commit `adf3a4e`): Renut's XenosRecomp with banjo-nx's changes | The five FH1 shader features the translator lacked ([docs/shaders.md](../docs/shaders.md)): up to 64 temporary registers (FH1 uses up to r36), cube-map fetches in vertex shaders, a vertex input location for `NORMAL1`, the `POSITION1` interpolator, and the Xenos loop constants (32 packed constants in the shared block, bytes 1360-1487, `RENUT_SHARED_VECTORS` 85 to 93, decoded by `renutLoopConstant`; literals from the container keep winning) |

`thirdparty/uam` (uam 1.1.0 with SwitchWakerHD's seven patches, from sa2-nx 1.0.3.1) and the `tools/deko3d_*.py`
scripts (banjo-nx's, from sa2-nx 1.0.3.1) are unchanged, except the scripts' tool paths, which point at the Linux host
builds.
