"""Build a separate, altered DXVK Native 1.9.2b Android backend.
Original: Philip Rebohle / Joshua Ashton, zlib. Pinned mirror of upstream commit.
No game code or assets are used. Adapter code is specific to Cars-Android.
"""
import argparse
import pathlib
import shutil
import subprocess

PIN = "c8dc91fabd00cac11d697ccf07426e798393cd40"
p = argparse.ArgumentParser()
p.add_argument("source", type=pathlib.Path)
p.add_argument("ndk", type=pathlib.Path)
p.add_argument("build", type=pathlib.Path)
p.add_argument("payload", type=pathlib.Path)
p.add_argument("assets", type=pathlib.Path)
p.add_argument("--jobs", type=int, default=2)
a = p.parse_args()
src, ndk, build = a.source.resolve(), a.ndk.resolve(), a.build.resolve()
def run(*args):
    subprocess.run([str(x) for x in args], check=True)
if subprocess.check_output(["git","-C",str(src),"rev-parse","HEAD"],text=True).strip() != PIN:
    raise SystemExit("Unexpected DXVK legacy revision")
if subprocess.check_output(["git","-C",str(src),"status","--porcelain"],text=True).strip():
    raise SystemExit("Legacy preparation requires a clean pinned checkout")
def replace(path, old, new):
    f = src / path
    s = f.read_text()
    if s.count(old) != 1:
        raise SystemExit("Legacy patch context mismatch: " + path + ": " + old[:90])
    f.write_text(s.replace(old,new))
def write(path, data):
    f = src / path
    f.parent.mkdir(parents=True,exist_ok=True)
    f.write_text(data)
# ARM64 portability, use compiler builtins/scalar fallback instead of x86 intrinsics.
replace("src/util/util_bit.h","#ifndef _MSC_VER","#if defined(__i386__) || defined(__x86_64__)\n#ifndef _MSC_VER")
replace("src/util/util_bit.h",'#include "util_likely.h"','#endif // x86 only\n#include <cstdint>\n#include "util_likely.h"')
replace("src/util/util_bit.h","#elif defined(__GNUC__) || defined(__clang__)\n    uint32_t res;","#elif defined(__aarch64__) || defined(__arm__)\n    return n ? __builtin_ctz(n) : 32;\n    #elif defined(__GNUC__) || defined(__clang__)\n    uint32_t res;")
replace("src/util/util_bit.h","#if defined(__GNUC__) || defined(__clang__) || defined(_MSC_VER)","#if defined(__i386__) || defined(__x86_64__)")
replace("src/util/sync/sync_spinlock.h","_mm_pause();",'#if defined(__aarch64__)\n        asm volatile("yield");\n#else\n        _mm_pause();\n#endif')
replace("src/util/util_vector.h","    __m128 value = _mm_load_ps(a.data);","    #if defined(__aarch64__)\n    for (unsigned i=0;i<4;++i) result.data[i]=a.data[i]==a.data[i]?a.data[i]:0.0f;\n    #else\n    __m128 value = _mm_load_ps(a.data);")
replace("src/util/util_vector.h","    _mm_store_ps(result.data, value);","    _mm_store_ps(result.data, value);\n    #endif")
# DXVK uses the Linux POSIX code on Android, without an SDL window.
replace("meson.build","  dxvk_platform = target_machine.system()","  dxvk_platform = target_machine.system()\n  if dxvk_platform == 'android'\n    dxvk_platform = 'linux'\n  endif")
replace("meson.build","    lib_sdl2    = dxvk_compiler.find_library('SDL2')","    if dxvk_wsi == 'android'\n      lib_sdl2 = declare_dependency()\n      lib_android = dxvk_compiler.find_library('android')\n    else\n      lib_sdl2 = dxvk_compiler.find_library('SDL2')\n    endif")
replace("src/wsi/meson.build","elif dxvk_wsi == 'sdl2'","elif dxvk_wsi == 'android'\n  wsi_src = ['android/wsi_android.cpp']\n  wsi_deps = [lib_android]\nelif dxvk_wsi == 'sdl2'")
replace("src/dxvk/meson.build","elif dxvk_wsi == 'sdl2'","elif dxvk_wsi == 'android'\n  dxvk_src += ['platform/dxvk_android_exts.cpp']\nelif dxvk_wsi == 'sdl2'")
# Native WSI and loader injection. The selected loader is installed before any
# DXVK instance is constructed, and remains live until device teardown.
replace("src/vulkan/vulkan_loader.cpp",
    "  static const PFN_vkGetInstanceProcAddr GetInstanceProcAddr = vkGetInstanceProcAddr;",
    """  static PFN_vkGetInstanceProcAddr proc = vkGetInstanceProcAddr;
  extern "C" __attribute__((visibility("default"))) void cars_dxvk_set_vulkan_proc(PFN_vkGetInstanceProcAddr p) { proc = p ? p : vkGetInstanceProcAddr; }
  extern "C" PFN_vkGetInstanceProcAddr cars_legacy_proc() { return proc; }
  static PFN_vkVoidFunction GetInstanceProcAddr(VkInstance instance,const char* name) {return proc(instance,name);}""")
# Match the bundled Vulkan core header (VK_HEADER_VERSION 182).
# NDK r28's Android header uses VkFormatFeatureFlags2 (Vulkan 1.3),
# which does not exist in the pinned 1.2.182 core header.
bin_dir = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
compat = pathlib.Path(__file__).resolve().parent / "vulkan-1.2.182"
core = (src / "include/vulkan/vulkan_core.h").read_text()
if not any(line.split() == ["#define", "VK_HEADER_VERSION", "182"] for line in core.splitlines()):
    raise SystemExit("Unexpected bundled Vulkan header version")
shutil.copy2(compat / "vulkan_android.h", src / "include/vulkan/vulkan_android.h")
# Give the legacy ELF a distinct SONAME, not only a different filename.
replace("src/d3d9/meson.build", "shared_library(so_prefix+'d3d9'+dll_ext", "shared_library(so_prefix+'d3d9_legacy'+dll_ext")
write("src/dxvk/platform/dxvk_android_exts.cpp",'''// Cars Android WSI adaptation (altered DXVK Native).
#include "../dxvk_platform_exts.h"
namespace dxvk {
DxvkPlatformExts DxvkPlatformExts::s_instance;
std::string_view DxvkPlatformExts::getName(){return "Cars Android WSI";}
DxvkNameSet DxvkPlatformExts::getInstanceExtensions(){DxvkNameSet names;names.add("VK_KHR_surface");names.add("VK_KHR_android_surface");return names;}
DxvkNameSet DxvkPlatformExts::getDeviceExtensions(uint32_t){return {};}
void DxvkPlatformExts::initInstanceExtensions(){}
void DxvkPlatformExts::initDeviceExtensions(const DxvkInstance*){}
}
''')
write("src/wsi/android/wsi_android.cpp",'''// Cars Android WSI adaptation (altered DXVK Native).
#include "../wsi_window.h"
#include "../wsi_presenter.h"
#include <android/native_window.h>
#include <vulkan/vulkan_android.h>
#include <algorithm>
#include <cstring>
namespace {
ANativeWindow* active=nullptr;
HMONITOR monitor(){return reinterpret_cast<HMONITOR>(uintptr_t(1));}
ANativeWindow* window(HWND h){return h==reinterpret_cast<HWND>(active)?active:nullptr;}
uint32_t width(){return active?uint32_t(std::max(1,ANativeWindow_getWidth(active))):960;}
uint32_t height(){return active?uint32_t(std::max(1,ANativeWindow_getHeight(active))):540;}
}
extern "C" __attribute__((visibility("default"))) void dxvk_android_set_window(ANativeWindow* w){active=w;}
extern "C" PFN_vkGetInstanceProcAddr cars_legacy_proc();
namespace dxvk::wsi {
HMONITOR getDefaultMonitor(){return active?monitor():nullptr;}
HMONITOR enumMonitors(uint32_t i){return i==0?getDefaultMonitor():nullptr;}
bool getDisplayName(HMONITOR m,WCHAR (&name)[32]){
 if(m!=monitor()||!active)return false;
 std::memset(name,0,sizeof(name));const char label[]="Android display";for(unsigned i=0;i<sizeof(label);++i)name[i]=label[i];return true;
}
bool getDesktopCoordinates(HMONITOR m,RECT* r){if(m!=monitor()||!r||!active)return false;*r={0,0,LONG(width()),LONG(height())};return true;}
bool getDisplayMode(HMONITOR m,uint32_t i,WsiMode* mode){
 if(m!=monitor()||!mode||!active||i>1)return false;
 const uint32_t w=i?640:width(),h=i?480:height();
 if(i&&w==width()&&h==height())return false;
 *mode={w,h,{60,1},32,false};return true;
}
bool getCurrentDisplayMode(HMONITOR m,WsiMode* mode){return getDisplayMode(m,0,mode);}
bool getDesktopDisplayMode(HMONITOR m,WsiMode* mode){return getDisplayMode(m,0,mode);}
void getWindowSize(HWND h,uint32_t* w,uint32_t* v){if(w)*w=window(h)?width():0;if(v)*v=window(h)?height():0;}
void resizeWindow(HWND,DxvkWindowState*,uint32_t,uint32_t){} // Java owns the surface geometry.
bool setWindowMode(HMONITOR m,HWND h,const WsiMode* mode,bool){return m==monitor()&&window(h)&&mode&&mode->width&&mode->height;}
bool enterFullscreenMode(HMONITOR m,HWND h,DxvkWindowState*,bool){return m==monitor()&&window(h);}
bool leaveFullscreenMode(HWND h,DxvkWindowState*){return window(h)!=nullptr;}
bool restoreDisplayMode(HMONITOR m){return m==monitor()&&active;}
HMONITOR getWindowMonitor(HWND h){return window(h)?monitor():nullptr;}
bool isWindow(HWND h){return window(h)!=nullptr;}
VkResult createSurface(HWND h,const Rc<vk::InstanceFn>& vki,VkSurfaceKHR* out){
 auto* w=window(h);if(!w||!out)return VK_ERROR_INITIALIZATION_FAILED;
 auto proc=reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(cars_legacy_proc()(vki->instance(),"vkCreateAndroidSurfaceKHR"));
 if(!proc)return VK_ERROR_EXTENSION_NOT_PRESENT;
 VkAndroidSurfaceCreateInfoKHR info{};info.sType=VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;info.window=w;
 return proc(vki->instance(),&info,nullptr,out);
}
}
''')
# DXVK native WSI header can be included by other modules.
replace("include/native/wsi/native_wsi.h","#elif DXVK_WSI_SDL2","#elif defined(DXVK_WSI_ANDROID)\n// Cars Android uses opaque HWND and HMONITOR in windows_base.h.\n#elif DXVK_WSI_SDL2")
replace("src/vulkan/vulkan_presenter.cpp","namespace dxvk::vk {",'''#include <atomic>
namespace dxvk::vk {
  static std::atomic<uint64_t> carsPresents{0};
  extern "C" __attribute__((visibility("default"))) uint64_t cars_dxvk_present_count(){return carsPresents.load(std::memory_order_relaxed);}''')
replace("src/vulkan/vulkan_presenter.cpp","    VkResult status = m_vkd->vkQueuePresentKHR(m_device.queue, &info);","    VkResult status = m_vkd->vkQueuePresentKHR(m_device.queue, &info);\n    if(status==VK_SUCCESS||status==VK_SUBOPTIMAL_KHR)carsPresents.fetch_add(1,std::memory_order_relaxed);")
replace("src/vulkan/vulkan_presenter.cpp","swapInfo.preTransform           = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;","swapInfo.preTransform           = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;")
# A suboptimal Android landscape present is still valid; do not rebuild per frame.
replace("src/d3d9/d3d9_swapchain.cpp","    VkResult status = m_device->waitForSubmission(&m_presentStatus);\n\n    if (status != VK_SUCCESS)","    VkResult status = m_device->waitForSubmission(&m_presentStatus);\n\n    if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR)")
# Single viewport D3D9 does not require the multiViewport Vulkan feature.
replace("src/d3d9/d3d9_device.cpp","enabled.core.features.multiViewport = VK_TRUE;","enabled.core.features.multiViewport = supported.core.features.multiViewport;")
# Android app_process starts in a non-writable cwd. The old state cache
# attempts create_directories("") after an unsuccessful relative file open.
# Treat an unavailable cache as optional, not a fatal device error.
replace("src/util/platform/util_env_linux.cpp",
    "    return std::filesystem::create_directories(path);",
    """    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return !ec && std::filesystem::is_directory(path, ec) && !ec;""")
replace("src/dxvk/dxvk_state_cache.cpp",
    "      file.write(data, size);",
    """      if (!file) Logger::warn("DXVK: State cache unavailable; continuing without disk cache");
      else file.write(data, size);""")
# Diagnose the three stages of CreateDeviceEx. Catch standard exceptions in
# the same DSO that throws them, instead of crossing independent libc++ ABIs.
replace("src/d3d9/d3d9_interface.cpp",
    "      auto dxvkDevice = dxvkAdapter->createDevice(m_instance, D3D9DeviceEx::GetDeviceFeatures(dxvkAdapter));",
    """      Logger::info("Cars legacy: creating Vulkan device");
      auto dxvkDevice = dxvkAdapter->createDevice(m_instance, D3D9DeviceEx::GetDeviceFeatures(dxvkAdapter));
      Logger::info("Cars legacy: creating D3D9 device");""")
replace("src/d3d9/d3d9_interface.cpp",
    "      HRESULT hr = device->InitialReset(pPresentationParameters, pFullscreenDisplayMode);",
    """      Logger::info("Cars legacy: initial reset / swapchain");
      HRESULT hr = device->InitialReset(pPresentationParameters, pFullscreenDisplayMode);""")
replace("src/d3d9/d3d9_interface.cpp",
    """    catch (const DxvkError& e) {
      Logger::err(e.message());
      return D3DERR_NOTAVAILABLE;
    }

    return D3D_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D9InterfaceEx::GetAdapterLUID""",
    """    catch (const DxvkError& e) {
      Logger::err(e.message());
      return D3DERR_NOTAVAILABLE;
    }
    catch (const std::exception& e) {
      Logger::err(str::format("Cars legacy: CreateDevice exception: ", e.what()));
      return D3DERR_NOTAVAILABLE;
    }
    catch (...) {
      Logger::err("Cars legacy: unknown CreateDevice exception");
      return D3DERR_NOTAVAILABLE;
    }

    return D3D_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D9InterfaceEx::GetAdapterLUID""")
# Keep all other mandatory features; don't claim unsupported BC/clip/depth support.
build.mkdir(parents=True,exist_ok=True)
cross = build / "cross.ini"
cross.write_text(f"""[binaries]
c = ['{bin_dir}/clang', '--target=aarch64-linux-android29', '-fno-emulated-tls']
cpp = ['{bin_dir}/clang++', '--target=aarch64-linux-android29', '-fno-emulated-tls']
ar = '{bin_dir}/llvm-ar'
strip = '{bin_dir}/llvm-strip'
[built-in options]
cpp_args = ['-include', 'cstdint', '-include', 'cstring', '-Wno-everything']
cpp_link_args = ['-static-libstdc++', '-Wl,-z,max-page-size=16384']
c_link_args = ['-Wl,-z,max-page-size=16384']
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
""")
run("git","-C",src,"diff","--check")
run("meson","setup",build/"native",src,"--cross-file",cross,"--buildtype=release",
    "-Ddxvk_native_force=true","-Ddxvk_native_wsi=android","-Denable_dxgi=false","-Denable_d3d10=false","-Denable_d3d11=false")
run("ninja","-C",build/"native","-j",a.jobs)
lib=build/"native/src/d3d9/libdxvk_d3d9_legacy.so"
dynamic=subprocess.check_output([str(bin_dir/"llvm-readelf"),"-d",str(lib)],text=True)
if "(SONAME)" not in dynamic or "[libdxvk_d3d9_legacy.so]" not in dynamic:
    raise SystemExit("Unexpected legacy ELF SONAME")
symbols=subprocess.check_output([str(bin_dir/"llvm-nm"),"-D","--defined-only",str(lib)],text=True)
for name in ("Direct3DCreate9","dxvk_android_set_window","cars_dxvk_set_vulkan_proc","cars_dxvk_present_count"):
    if not any(line.split() and line.split()[-1]==name for line in symbols.splitlines()):
        raise SystemExit("Missing legacy symbol: "+name)
# Link SONAME must differ from the modern backend, otherwise dlopen may alias.
# Both use the same guest COM contract but are loaded separately per game run.
dest=a.payload/"lib/arm64-v8a/libdxvk_d3d9_legacy.so"
dest.parent.mkdir(parents=True,exist_ok=True)
shutil.copy2(lib,dest)
run(bin_dir/"llvm-strip","--strip-unneeded",dest)
a.assets.mkdir(parents=True,exist_ok=True)
shutil.copy2(src/"LICENSE",a.assets/"LICENSE-DXVK-LEGACY.txt")
shutil.copy2(src/"include/vulkan/vulkan_android.h",a.assets/"DXVK-LEGACY-vulkan_android.h")
shutil.copy2(compat/"LICENSE.txt",a.assets/"LICENSE-VULKAN-HEADERS-1.2.182.txt")
(a.assets/"DXVK-LEGACY-SOURCE.txt").write_text("DXVK Native 1.9.2b (altered Android WSI build), upstream Philip Rebohle/Joshua Ashton: "+PIN+"\nMirror: https://github.com/misyltoad/dxvk-native/tree/"+PIN+"\nReproducible changes: android/third_party/build_legacy_dxvk.py in Cars-Android.\n")
print(dest)
