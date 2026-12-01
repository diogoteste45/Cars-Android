"""Ajusta a apresentação do DXVK Native no Android e expõe o contador de quadros."""
from pathlib import Path
import sys

root = Path(sys.argv[1])


def replace(path, old, new):
    file = root / path
    text = file.read_text()
    if text.count(old) != 1:
        raise SystemExit(f"Contexto alterado: {path}: {old[:90]}")
    file.write_text(text.replace(old, new))


source = "src/dxvk/dxvk_presenter.cpp"
replace(source, "#include <algorithm>", """#include <algorithm>
#include <atomic>""")
replace(source, "namespace dxvk {", """namespace dxvk {
#ifdef __ANDROID__
  static std::atomic<uint64_t> carsPresentCount{0u};

  extern "C" __attribute__((visibility("default")))
  uint64_t cars_dxvk_present_count() {
    return carsPresentCount.load(std::memory_order_relaxed);
  }
#endif""")
replace("src/d3d9/d3d9.sym", "    cars_dxvk_set_vulkan_proc;", """    cars_dxvk_set_vulkan_proc;
    cars_dxvk_present_count;""")
replace("src/dxvk/dxvk_presenter.h", "    void updateSwapChain();", """#ifdef __ANDROID__
    VkSurfaceCapabilitiesKHR m_androidCaps = {};
    bool m_reportedSuboptimal = false;
    bool androidSurfaceChanged();
#endif

    void updateSwapChain();""")
replace(source, """    if (m_acquireStatus != VK_SUCCESS && m_swapchain)
      Logger::info""", """    bool acquired = m_acquireStatus == VK_SUCCESS;
#ifdef __ANDROID__
    // A imagem e o semáforo também são válidos após SUBOPTIMAL.
    acquired |= m_acquireStatus == VK_SUBOPTIMAL_KHR;
#endif
    if (!acquired && m_swapchain)
      Logger::info""")
replace(source, "    if (m_acquireStatus != VK_SUCCESS || !m_swapchain) {",
        "    if (!acquired || !m_swapchain) {")
replace(source, """    if (status >= 0) {
      m_acquireStatus""", """#ifdef __ANDROID__
    const bool suboptimal = status == VK_SUBOPTIMAL_KHR || m_acquireStatus == VK_SUBOPTIMAL_KHR;
    if (status == VK_SUCCESS || status == VK_SUBOPTIMAL_KHR)
      carsPresentCount.fetch_add(1u, std::memory_order_relaxed);
    else
      Logger::err(str::format("vkQueuePresentKHR VkResult=", int32_t(status)));
#endif

    if (status >= 0) {
      m_acquireStatus""")
replace(source, """    if (status != VK_SUCCESS) {
      Logger::info(str::format("Presenter: Got ", status, ", recreating swapchain"));""", """    bool recreate = status != VK_SUCCESS;
#ifdef __ANDROID__
    if (status >= 0 && suboptimal)
      recreate = androidSurfaceChanged();
#endif

    if (recreate) {
      Logger::info(str::format("Presenter: Got ", status, ", recreating swapchain"));""")
replace(source, "  VkResult Presenter::recreateSwapChain() {", """#ifdef __ANDROID__
  bool Presenter::androidSurfaceChanged() {
    VkSurfaceCapabilitiesKHR caps = {};
    const VkResult result = m_vki->vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
      m_device->adapter()->handle(), m_surface, &caps);
    if (result != VK_SUCCESS) {
      Logger::err(str::format("vkGetPhysicalDeviceSurfaceCapabilitiesKHR VkResult=", int32_t(result)));
      return true;
    }

    const auto extent = pickImageExtent(caps, m_preferredExtent);
    const auto previous = pickImageExtent(m_androidCaps, m_preferredExtent);
    const bool changed = caps.currentTransform != m_androidCaps.currentTransform
                      || caps.supportedTransforms != m_androidCaps.supportedTransforms
                      || extent.width != previous.width || extent.height != previous.height;
    if (!changed && !m_reportedSuboptimal) {
      Logger::info("WSI Android: superfície estável, mantendo swapchain após SUBOPTIMAL");
      m_reportedSuboptimal = true;
    }
    return changed;
  }
#endif

  VkResult Presenter::recreateSwapChain() {""")
replace(source, "    swapInfo.preTransform           = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;", """    swapInfo.preTransform           = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
#ifdef __ANDROID__
    const auto& surfaceCaps = caps.surfaceCapabilities;
    if (!(surfaceCaps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR))
      swapInfo.preTransform = surfaceCaps.currentTransform;
    Logger::info(str::format("WSI Android: currentTransform=", uint32_t(surfaceCaps.currentTransform),
      " supportedTransforms=", uint32_t(surfaceCaps.supportedTransforms),
      " preTransform=", uint32_t(swapInfo.preTransform),
      " extent=", imageExtent.width, "x", imageExtent.height));
#endif""")
replace(source, "    // Import actual swap chain images", """#ifdef __ANDROID__
    m_androidCaps = caps.surfaceCapabilities;
    m_reportedSuboptimal = false;
#endif

    // Import actual swap chain images""")
replace(source, """    if (vr != VK_SUCCESS)
      Logger::err(str::format("Presenter: Failed to create Vulkan surface: ", vr));""", """    if (vr != VK_SUCCESS) {
      m_surface = VK_NULL_HANDLE;
      Logger::err(str::format("Presenter: Failed to create Vulkan surface: ", vr));
    }""")
