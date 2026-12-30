# X51Z push-pull and calibration sources

Public sources: `x51z_pp.py`, `pingpong_amd_z.cpp`, `pp_cu2cu.cpp`, and `pp_sm2sm.cu`.

Historical sealed summary, not rerun:

- Cross-vendor push-push RTT: `2.42 µs` (five runs, `N=10000`, `10000/10000` integrity checks, zero errors).
- The archived protocol uses W_A in GTT and W_B in NVIDIA framebuffer memory with local polling; it is not a pure VRAM↔VRAM measurement.
- Pull-path comparison: `5.12 µs`.
- A separate direct `2.649 µs` figure is not represented as sealed or rerun.

The Python runner and partner programs use caller-supplied `DP2P_AMD_BDF`; the KFD partner also requires `DP2P_AMD_RENDER_MINOR`. `pp_sm2sm.cu` accepts `DP2P_NV_BDF` when a specific NVIDIA device is required. Calibration sources are provided for reproduction, but no new GPU run or HIP build was performed during packaging.
