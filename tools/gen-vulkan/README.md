# gen-vulkan

Generates `runtime/src/vk_generated.cpp` from the Khronos `vk.xml` registry: one guest-callable shim per Vulkan command, and the code that rewrites the pointers inside Vulkan structs (including `pNext` chains) from guest to host addresses for the length of a call.

    python3 tools/gen-vulkan/gen_vulkan.py <path to vk.xml> runtime/src/vk_generated.cpp

The registry and headers must be from the same Vulkan-Headers revision. `runtime/CMakeLists.txt` pins that revision (it fetches the headers at configure time); use `registry/vk.xml` from the same checkout. The generator prints the commands it leaves out (ray tracing builds, micromaps and other commands whose arguments hold host addresses).

Commands written by hand in `runtime/src/vk.cpp` are listed in `MANUAL` at the top of the script.
