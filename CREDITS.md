# Credits

*Alter Echo* was developed by Outrage Games and published by THQ. This unofficial project contains none of its files.

## Made by
- **glhj2814**: direction and playtesting
- **[Claude](https://claude.com/claude-code)** (Anthropic's AI model): much of the port's code, tests and documentation

## In the port
| Component | Author | Licence |
|---|---|---|
| [XboxXBERecomp](https://github.com/TGP482/XboxXBERecomp), recompiler and runtime | TGP482 | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | Omar Cornut and contributors | MIT |
| [SDL 3](https://github.com/libsdl-org/SDL) | Sam Lantinga and contributors | zlib |
| [HIDAPI](https://github.com/libusb/hidapi), in SDL | Alan Ott, Signal 11 Software | BSD-style |
| [SMAA](https://github.com/iryoku/smaa) | Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez | MIT |
| [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK): FSR 1, FSR 3 and frame generation | Advanced Micro Devices, Inc. | MIT |
| [toml++](https://github.com/marzer/tomlplusplus) | Mark Gillard | MIT |
| [Zydis](https://github.com/zyantific/zydis) | Florian Bernd, Joel Hoener and contributors | MIT |
| [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler) | Microsoft, LLVM contributors | LLVM Release License |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | The Khronos Group | Apache 2.0 / MIT |
| [LLVM](https://github.com/llvm/llvm-project): Clang and LLD, in the release's `compiler` folder | LLVM contributors | Apache 2.0 with LLVM exceptions |

The licence of this project and the notices of the parts above are in [LICENSE.md](LICENSE.md), `sdk/LICENSE` and `sdk/THIRD_PARTY.txt`
(`THIRD_PARTY.txt` in a release).

## Downloaded by the player, not included
The launcher's optional HD textures use [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (Xintao Wang and contributors, BSD-3-Clause)
with its program [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan) (MIT), fetched from its own release when the player installs them.

## Used for analysis and testing, not included
- [Ghidra](https://github.com/NationalSecurityAgency/ghidra), National Security Agency
- [XbSymbolDatabase](https://github.com/Cxbx-Reloaded/XbSymbolDatabase), the XbSymbolDatabase authors
- [Capstone](https://github.com/capstone-engine/capstone), Nguyen Anh Quynh and contributors
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp), hedge-dev: the function layout and instruction hooks the recompiler follows
- [xemu](https://github.com/xemu-project/xemu), Matt Borgerson and contributors
