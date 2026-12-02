"""Acrescenta um ponto de entrada para receber o loader Vulkan do Android."""
from pathlib import Path
import sys

source = Path(sys.argv[1])
loader = source / "src/vulkan/vulkan_loader.cpp"
text = loader.read_text()
anchor = "  static std::pair<HMODULE, PFN_vkGetInstanceProcAddr> loadVulkanLibrary() {"
if text.count(anchor) != 1:
    raise SystemExit("Ponto de entrada do loader DXVK mudou")
custom = """#ifdef __ANDROID__
  static PFN_vkGetInstanceProcAddr carsVulkanProc = nullptr;

  extern "C" __attribute__((visibility("default")))
  void cars_dxvk_set_vulkan_proc(PFN_vkGetInstanceProcAddr proc) {
    carsVulkanProc = proc;
  }
#endif

"""
text = text.replace(anchor, custom + anchor + """
#ifdef __ANDROID__
    if (carsVulkanProc)
      return { nullptr, carsVulkanProc };
#endif""")
loader.write_text(text)
symbols = source / "src/d3d9/d3d9.sym"
text = symbols.read_text()
anchor = "    dxvk_android_set_window;"
if text.count(anchor) != 1:
    raise SystemExit("Exportações Android do DXVK mudaram")
symbols.write_text(text.replace(anchor, anchor + "\n    cars_dxvk_set_vulkan_proc;"))
