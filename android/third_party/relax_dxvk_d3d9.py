"""Caminho experimental para D3D9 Android, aplicado após o patch da revisão fixada."""
from pathlib import Path
import sys

root = Path(sys.argv[1])


def replace(file, before, after):
    path = root / "src/dxvk" / file
    text = path.read_text()
    if text.count(before) != 1:
        raise SystemExit(f"Ponto de alteração mudou em {file}: {before[:100]}")
    path.write_text(text.replace(before, after))


features = "dxvk_device_info.cpp"
replace(features, "    #define ENABLE_FEATURE(version", """    const bool relaxCars = env::getEnvVar("CARS_DXVK_RELAX") == "1";
    #define ENABLE_FEATURE(version""")
for group, name in [
    ("core.features", "multiViewport"),
    ("vk11", "storageBuffer16BitAccess"),
    ("vk12", "storageBuffer8BitAccess"),
]:
    replace(features, f"ENABLE_FEATURE({group}, {name}, true)",
            f"ENABLE_FEATURE({group}, {name}, !relaxCars)")
for number in (5, 6):
    replace(features, f"ENABLE_EXT_FEATURE(khrMaintenance{number}, maintenance{number}, true)",
            f"ENABLE_EXT_FEATURE(khrMaintenance{number}, maintenance{number}, !relaxCars)")

replace(features, "    std::optional<std::string> firstMissing;", """    std::optional<std::string> firstMissing;
    if (env::getEnvVar("CARS_DXVK_RELAX") == "1") {
      for (const auto& f : getFeatureList()) {
        std::string_view name = f.readableName;
        if (!*f.featureEnabled && (name == "multiViewport" || name == "storageBuffer16BitAccess"
          || name == "storageBuffer8BitAccess" || name == "maintenance5" || name == "maintenance6"))
          Logger::warn(str::format("[ATENÇÃO] requisito relaxado: ",
            f.extensionSupported ? f.extensionSupported->extensionName : f.readableName));
      }
    }""")
replace(features, "    // Disable unified layouts if disabled via config", """    if (!m_featuresSupported.khrMaintenance5.maintenance5 ||
        !m_featuresSupported.khrMaintenance6.maintenance6) {
      m_featuresSupported.extDescriptorHeap.descriptorHeap = VK_FALSE;
      m_featuresSupported.extDescriptorBuffer.descriptorBuffer = VK_FALSE;
      m_featuresSupported.extGraphicsPipelineLibrary.graphicsPipelineLibrary = VK_FALSE;
      m_featuresSupported.extShaderModuleIdentifier.shaderModuleIdentifier = VK_FALSE;
    }

    // Disable unified layouts if disabled via config""")

replace("dxvk_cmdlist.h", "      m_vkd->vkCmdBindDescriptorSets2KHR(getCmdBuffer(cmdBuffer), info);", """      auto cmd = getCmdBuffer(cmdBuffer);

      if (m_deviceMaintenance6 && m_vkd->vkCmdBindDescriptorSets2KHR) {
        m_vkd->vkCmdBindDescriptorSets2KHR(cmd, info);
        return;
      }

      if (info->pNext)
        throw DxvkError("vkCmdBindDescriptorSets2KHR: estrutura adicional exige maintenance6");

      auto bind = [&](VkPipelineBindPoint point) {
        m_vkd->vkCmdBindDescriptorSets(cmd, point, info->layout, info->firstSet,
          info->descriptorSetCount, info->pDescriptorSets,
          info->dynamicOffsetCount, info->pDynamicOffsets);
      };

      if (info->stageFlags & VK_SHADER_STAGE_ALL_GRAPHICS)
        bind(VK_PIPELINE_BIND_POINT_GRAPHICS);
      if (info->stageFlags & VK_SHADER_STAGE_COMPUTE_BIT)
        bind(VK_PIPELINE_BIND_POINT_COMPUTE);""")
replace("dxvk_cmdlist.h", """      m_vkd->vkCmdBindIndexBuffer2KHR(getCmdBuffer(),
        buffer, offset, size, indexType);""", """      if (m_deviceMaintenance5 && m_vkd->vkCmdBindIndexBuffer2KHR)
        m_vkd->vkCmdBindIndexBuffer2KHR(getCmdBuffer(), buffer, offset, size, indexType);
      else if (buffer)
        m_vkd->vkCmdBindIndexBuffer(getCmdBuffer(), buffer, offset, indexType);""")
replace("dxvk_cmdlist.h", "      m_vkd->vkCmdPushConstants2KHR(getCmdBuffer(cmdBuffer), info);", """      auto cmd = getCmdBuffer(cmdBuffer);
      if (m_deviceMaintenance6 && m_vkd->vkCmdPushConstants2KHR) {
        m_vkd->vkCmdPushConstants2KHR(cmd, info);
      } else {
        if (info->pNext)
          throw DxvkError("vkCmdPushConstants2KHR: estrutura adicional exige maintenance6");
        m_vkd->vkCmdPushConstants(cmd, info->layout, info->stageFlags, info->offset,
          info->size, info->pValues);
      }""")

replace("dxvk_context.cpp", """    const DxvkViewport*       viewports) {
    for""", """    const DxvkViewport*       viewports) {
    if (viewportCount > 1u && !m_device->features().core.features.multiViewport)
      throw DxvkError("Mais de um viewport exige multiViewport");
    for""")
replace("dxvk_memory.cpp", """VkBufferViewCreateInfo info = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, &flags };""",
        """VkBufferViewCreateInfo info = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
        if (m_device->features().khrMaintenance5.maintenance5)
          info.pNext = &flags;""")

replace("dxvk_shader.cpp", """    auto& moduleInfo = m_moduleInfos[m_stageCount].moduleInfo;""",
"""    const auto& features = m_device->features();
    if (!features.vk11.storageBuffer16BitAccess || !features.vk12.storageBuffer8BitAccess ||
        !features.core.features.multiViewport) {
      for (const auto& instruction : codeBuffer) {
        if (instruction.opCode() != spv::OpCapability)
          continue;
        const uint32_t cap = instruction.arg(1);
        if ((!features.vk11.storageBuffer16BitAccess && cap == spv::CapabilityStorageBuffer16BitAccess) ||
            (!features.vk12.storageBuffer8BitAccess && cap == spv::CapabilityStorageBuffer8BitAccess) ||
            (!features.core.features.multiViewport && cap == spv::CapabilityMultiViewport))
          throw DxvkError(str::format("SPIR-V: dispositivo não suporta OpCapability ", cap));
      }
    }

    auto& moduleInfo = m_moduleInfos[m_stageCount].moduleInfo;""")
replace("dxvk_shader.cpp", """    stageInfo.pSpecializationInfo = specInfo;

    m_stageCount++;
  }
  

  void DxvkShaderStageInfo::addStage(""", """    stageInfo.pSpecializationInfo = specInfo;

    if (!features.khrMaintenance5.maintenance5) {
      auto vk = m_device->vkd();
      VkResult result = vk->vkCreateShaderModule(vk->device(), &moduleInfo, nullptr, &stageInfo.module);
      if (result != VK_SUCCESS)
        throw DxvkError(str::format("vkCreateShaderModule VkResult=", int32_t(result)));
      stageInfo.pNext = nullptr;
    }

    m_stageCount++;
  }
  

  void DxvkShaderStageInfo::addStage(""")
replace("dxvk_shader.cpp", """  DxvkShaderStageInfo::~DxvkShaderStageInfo() {

  }""", """  DxvkShaderStageInfo::~DxvkShaderStageInfo() {
    auto vk = m_device->vkd();
    for (uint32_t i = 0; i < m_stageCount; i++) {
      if (m_stageInfos[i].module)
        vk->vkDestroyShaderModule(vk->device(), m_stageInfos[i].module, nullptr);
    }
  }""")

device = "dxvk_device.cpp"
replace(device, '#include "dxvk_shader_ir.h"', '#include "dxvk_shader_ir.h"\n#include "dxvk_shader.h"')
replace(device, """    VkImageSubresource2KHR subresourceInfo""",
"""    if (!m_features.khrMaintenance5.maintenance5) {
      VkImage image = VK_NULL_HANDLE;
      VkResult result = m_vkd->vkCreateImage(m_vkd->device(), &info, nullptr, &image);
      if (result != VK_SUCCESS)
        throw DxvkError(str::format("vkCreateImage (layout linear) VkResult=", int32_t(result)));
      VkSubresourceLayout layout = {};
      m_vkd->vkGetImageSubresourceLayout(m_vkd->device(), image, &subresource, &layout);
      m_vkd->vkDestroyImage(m_vkd->device(), image, nullptr);
      return layout;
    }

    VkImageSubresource2KHR subresourceInfo""")
replace(device, """    auto mappingInfo = layout->getMappingInfo();

    VkShaderModuleCreateInfo moduleInfo = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    moduleInfo.codeSize = stage.size;
    moduleInfo.pCode = stage.code;

    if (canUseDescriptorHeap())
      moduleInfo.pNext = &mappingInfo;""", """    DxvkShaderStageInfo shaderStage(this, layout);
    shaderStage.addStage(VK_SHADER_STAGE_COMPUTE_BIT,
      SpirvCodeBuffer(stage.size / sizeof(uint32_t), stage.code), stage.spec);""")
replace(device, """    VkPipelineShaderStageCreateInfo& stageInfo = pipelineInfo.stage;
    stageInfo = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, &moduleInfo };
    stageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stageInfo.pName = "main";
    stageInfo.pSpecializationInfo = stage.spec;""", """    pipelineInfo.stage = *shaderStage.getStageInfos();""")
path = root / "src/dxvk" / device
source = path.read_text()
begin = source.index("    constexpr size_t MaxStages = 3u;")
end = source.index("    // Attachment format infos", begin)
path.write_text(source[:begin] + """    DxvkShaderStageInfo stageInfos(this, layout);
    auto add = [&](VkShaderStageFlagBits type, const util::DxvkBuiltInShaderStage& stage) {
      if (stage.code)
        stageInfos.addStage(type, SpirvCodeBuffer(stage.size / sizeof(uint32_t), stage.code), stage.spec);
    };
    add(VK_SHADER_STAGE_VERTEX_BIT, state.vs);
    add(VK_SHADER_STAGE_GEOMETRY_BIT, state.gs);
    add(VK_SHADER_STAGE_FRAGMENT_BIT, state.fs);

""" + source[end:])
replace(device, "stageInfos.size();", "stageInfos.getStageCount();")
replace(device, "stageInfos.data();", "stageInfos.getStageInfos();")
replace("dxvk_graphics.cpp", """    if (flags.flags)
      flags.pNext = std::exchange(info.pNext, &flags);

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult vr = vk->vkCreateGraphicsPipelines(vk->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);

    if (vr != VK_SUCCESS) {""", """    if (flags.flags) {
      if (m_device->features().khrMaintenance5.maintenance5)
        flags.pNext = std::exchange(info.pNext, &flags);
      else if (flags.flags >> 32)
        throw DxvkError("Flags de pipeline de 64 bits exigem maintenance5");
      else
        info.flags = VkPipelineCreateFlags(flags.flags);
    }

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult vr = vk->vkCreateGraphicsPipelines(vk->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);

    if (vr != VK_SUCCESS) {""")

instance = "dxvk_instance.cpp"
replace(instance, "      VkResult status = m_vkl->vkCreateInstance", """      Logger::info(str::format("API solicitada pelo DXVK: ",
        VK_API_VERSION_MAJOR(appInfo.apiVersion), ".", VK_API_VERSION_MINOR(appInfo.apiVersion)));
      VkResult status = m_vkl->vkCreateInstance""")

logger = root / "src/util/log/log.cpp"
header = logger.with_suffix(".h")
for path, before, after in [
    (header, "    bool              m_initialized = false;", """    bool              m_initialized = false;
    std::string       m_carsLogDirectory;"""),
    (logger, "      if (!std::exchange(m_initialized, true)) {", """      const auto directory = env::getEnvVar("DXVK_LOG_PATH");
      if (!m_initialized || m_carsLogDirectory != directory) {
        m_initialized = true;
        m_carsLogDirectory = directory;
        m_fileStream = std::ofstream();"""),
    (logger, '    std::string exeName = env::getExeBaseName();', """#ifdef __ANDROID__
    return path + "cars_" + base;
#endif
    std::string exeName = env::getExeBaseName();"""),
]:
    text = path.read_text()
    if text.count(before) != 1:
        raise SystemExit(f"Ponto do logger mudou em {path}")
    path.write_text(text.replace(before, after))

replace("dxvk_cmdlist.h", "    DxvkDevice*               m_device;", """    DxvkDevice*               m_device;
    bool                      m_deviceMaintenance5;
    bool                      m_deviceMaintenance6;""")
replace("dxvk_cmdlist.cpp", """  : m_device        (device),
    m_vkd           (device->vkd()),""", """  : m_device        (device),
    m_deviceMaintenance5(device->features().khrMaintenance5.maintenance5),
    m_deviceMaintenance6(device->features().khrMaintenance6.maintenance6),
    m_vkd           (device->vkd()),""")

replace("dxvk_context.cpp", """    drawGeneric<true>(count, draws);
  }""", """#ifdef __ANDROID__
    if (!m_device->features().khrMaintenance5.maintenance5 &&
        env::getEnvVar("CARS_VERIFY_INDEXED_QUAD") == "1") {
      if (!m_state.vi.indexBuffer.defined())
        throw DxvkError("DrawIndexed: sem index buffer Vulkan");
      const auto slice = m_state.vi.indexBuffer.getSliceInfo();
      const VkDeviceSize stride = m_state.vi.indexType == VK_INDEX_TYPE_UINT16 ? 2 : 4;
      for (uint32_t i = 0; i < count; ++i) {
        const VkDeviceSize start = VkDeviceSize(draws[i].firstIndex) * stride;
        const VkDeviceSize bytes = VkDeviceSize(draws[i].indexCount) * stride;
        if (start > slice.size || bytes > slice.size - start)
          throw DxvkError("DrawIndexed: intervalo excede a fatia do index buffer Vulkan");
        Logger::debug(str::format("Bind legado: buffer=", slice.buffer, " offset=", slice.offset,
          " primeiroByte=", start, " tipo=", m_state.vi.indexType == VK_INDEX_TYPE_UINT16 ? "UINT16" : "UINT32",
          " count=", draws[i].indexCount, " tamanho=", slice.size));
      }
    }
#endif
    drawGeneric<true>(count, draws);
  }""")
