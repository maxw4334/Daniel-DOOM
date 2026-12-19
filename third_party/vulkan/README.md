# Vulkan headers

`include/` holds the Khronos Group's Vulkan headers (Vulkan-Headers 1.3.275,
https://github.com/KhronosGroup/Vulkan-Headers), unchanged: `vulkan/` (core,
platform, Win32) and `vk_video/` (which `vulkan_core.h` includes).  They are
licensed Apache-2.0, as each file's SPDX line says.  Daniel DOOM only needs
the headers: SDL loads the Vulkan loader (`vulkan-1.dll`, `libvulkan.so.1`)
at run time.
