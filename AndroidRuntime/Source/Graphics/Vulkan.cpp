/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: Vulkan.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Serves libvulkan.so from vulkan-1.dll. Every entry point the
//              engine can obtain is a System V thunk over the loader's own
//              function. The engine is an Android client, so the one
//              platform-specific piece is the surface: VK_KHR_android_surface
//              is advertised in place of VK_KHR_win32_surface, and an Android
//              surface becomes a Win32 surface on the game window. Debug
//              messengers are accepted but never created, since the driver
//              would call their System V callbacks with the Windows convention.
#define VK_NO_PROTOTYPES
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vulkan/vulkan_core.h>
#include <vulkan/vulkan_win32.h>
#else
#ifdef __APPLE__
#define VK_USE_PLATFORM_METAL_EXT
#endif
#include <dlfcn.h>
#include <vulkan/vulkan_core.h>
#ifdef __APPLE__
#include <vulkan/vulkan_metal.h>
#else
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#endif
#endif

#include "Vulkan.h"
#include "../Platform.h"
#include "../Runtime.h"
#include "../Window.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoobWarrior::Android {

namespace {

constexpr const char *kAndroidSurface = "VK_KHR_android_surface";
constexpr VkStructureType kAndroidSurfaceCreateInfo = (VkStructureType)1000008000;

struct AndroidSurfaceCreateInfo {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    GameWindow *window;
};

#ifdef _WIN32
const char *HostSurface() { return VK_KHR_WIN32_SURFACE_EXTENSION_NAME; }
HMODULE sLoader = nullptr;
void *LoaderSymbol(const char *name) { return (void *)GetProcAddress(sLoader, name); }
#else
#ifdef __linux__
const char *HostSurface() {
    Uint32 count = 0;
    const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    for (Uint32 i = 0; i < count; ++i) {
        const char *name = extensions[i];
        if (!strcmp(name, "VK_KHR_wayland_surface") || !strcmp(name, "VK_KHR_xlib_surface") ||
            !strcmp(name, "VK_KHR_xcb_surface"))
            return name;
    }
    return kAndroidSurface;
}
#else
const char *HostSurface() { return VK_EXT_METAL_SURFACE_EXTENSION_NAME; }
#endif
void *sLoader = nullptr;
void *LoaderSymbol(const char *name) { return dlsym(sLoader, name); }
#endif
PFN_vkGetInstanceProcAddr sGipa = nullptr;
PFN_vkGetDeviceProcAddr sGdpa = nullptr;
PFN_vkCreateInstance sCreateInstance = nullptr;
PFN_vkEnumerateInstanceExtensionProperties sEnumerateInstanceExtensions = nullptr;

std::unordered_map<std::string, const VulkanThunk *> sThunks;
std::unordered_map<std::string, void *> sHandWritten;
std::set<std::string> sExported;
std::mutex sReportMutex;
std::set<std::string> sReported;
std::atomic<uint64_t> sFakeHandles{1};

void ReportOnce(const char *what, const char *name) {
    std::lock_guard lock(sReportMutex);
    if (sReported.insert(std::string(what) + name).second)
        Log("[vulkan] %s %s", what, name);
}

template <typename F> void *Resolve(const char *name, F realLookup) {
    if (!name)
        return nullptr;
    if (auto it = sHandWritten.find(name); it != sHandWritten.end())
        return it->second;
    auto it = sThunks.find(name);
    if (it == sThunks.end()) {
        ReportOnce("no thunk for", name);
        return nullptr;
    }
    if (sExported.count(name))
        return it->second->thunk;
    void *real = (void *)realLookup();
    if (!real)
        return nullptr;
    *it->second->real = real;
    return it->second->thunk;
}

bool LoaderHasUsableDevice() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    VkResult r = sCreateInstance(&info, nullptr, &instance);
    if (r != VK_SUCCESS) {
        Log("[vulkan] probe vkCreateInstance failed (%d)", (int)r);
        return false;
    }
    auto enumerate = (PFN_vkEnumeratePhysicalDevices)sGipa(instance, "vkEnumeratePhysicalDevices");
    auto properties = (PFN_vkGetPhysicalDeviceProperties)sGipa(instance, "vkGetPhysicalDeviceProperties");
    auto destroy = (PFN_vkDestroyInstance)sGipa(instance, "vkDestroyInstance");
    uint32_t count = 0;
    enumerate(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    if (count)
        enumerate(instance, &count, devices.data());
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties p{};
        properties(d, &p);
        Log("[vulkan] device \"%s\" vendor 0x%x device 0x%x driver 0x%x api %u.%u.%u", p.deviceName, p.vendorID,
            p.deviceID, p.driverVersion, VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
            VK_API_VERSION_PATCH(p.apiVersion));
    }
    destroy(instance, nullptr);
    return count > 0;
}

}

}

using namespace NoobWarrior::Android;

extern "C" SYSV PFN_vkVoidFunction nwvk_vkGetInstanceProcAddr(VkInstance instance, const char *name) {
    return (PFN_vkVoidFunction)Resolve(name, [&] { return sGipa(instance, name); });
}

extern "C" SYSV PFN_vkVoidFunction nwvk_vkGetDeviceProcAddr(VkDevice device, const char *name) {
    return (PFN_vkVoidFunction)Resolve(name, [&] { return sGdpa(device, name); });
}

extern "C" SYSV VkResult nwvk_vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *count,
                                                                     VkExtensionProperties *props) {
    VkResult r = sEnumerateInstanceExtensions(layer, count, props);
    if (props && !layer && (r == VK_SUCCESS || r == VK_INCOMPLETE))
        for (uint32_t i = 0; i < *count; i++)
            if (strcmp(props[i].extensionName, HostSurface()) == 0) {
                strcpy(props[i].extensionName, kAndroidSurface);
                props[i].specVersion = 6;
            }
    return r;
}

extern "C" SYSV VkResult nwvk_vkCreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *,
                                               VkInstance *out) {
    VkInstanceCreateInfo info = *ci;
    std::vector<const char *> extensions;
    std::string list;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) {
        const char *name = ci->ppEnabledExtensionNames[i];
        if (strcmp(name, kAndroidSurface) == 0)
            name = HostSurface();
        extensions.push_back(name);
        list += std::string(list.empty() ? "" : " ") + name;
    }
    info.ppEnabledExtensionNames = extensions.data();

    std::vector<std::pair<VkBaseOutStructure *, VkBaseOutStructure *>> unlinked;
    auto *prev = (VkBaseOutStructure *)&info;
    for (auto *node = (VkBaseOutStructure *)info.pNext; node; node = node->pNext) {
        if (node->sType == VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT ||
            node->sType == VK_STRUCTURE_TYPE_DEBUG_REPORT_CALLBACK_CREATE_INFO_EXT) {
            unlinked.emplace_back(prev, node);
            prev->pNext = node->pNext;
            continue;
        }
        prev = node;
    }
    VkResult r = sCreateInstance(&info, nullptr, out);
    for (auto it = unlinked.rbegin(); it != unlinked.rend(); ++it)
        it->first->pNext = it->second;
    uint32_t api = ci->pApplicationInfo ? ci->pApplicationInfo->apiVersion : 0;
    Log("[vulkan] vkCreateInstance api %u.%u layers %u extensions [%s] -> %d", VK_API_VERSION_MAJOR(api),
        VK_API_VERSION_MINOR(api), ci->enabledLayerCount, list.c_str(), (int)r);
    return r;
}

namespace {
std::atomic<bool> sWindowSurfaceCreated{false};
}

extern "C" SYSV VkResult nwvk_vkCreateAndroidSurfaceKHR(VkInstance instance, const AndroidSurfaceCreateInfo *ci,
                                                        const VkAllocationCallbacks *, VkSurfaceKHR *surface) {
#ifdef __linux__
    GameWindow *target = ci && ci->window ? ci->window : MainGameWindow();
    if (!ci || ci->sType != kAndroidSurfaceCreateInfo || !target || !target->nativeHandle ||
        !SDL_Vulkan_CreateSurface(static_cast<SDL_Window *>(target->nativeHandle), instance, nullptr, surface)) {
        Log("[vulkan] SDL surface creation failed: %s", SDL_GetError());
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    sWindowSurfaceCreated = true;
    return VK_SUCCESS;
#elif defined(__APPLE__)
    auto createMetal = (PFN_vkCreateMetalSurfaceEXT)sGipa(instance, "vkCreateMetalSurfaceEXT");
    GameWindow *target = ci && ci->window ? ci->window : MainGameWindow();
    if (!createMetal || !ci || ci->sType != kAndroidSurfaceCreateInfo || !target || !target->nativeHandle) {
        Log("[vulkan] vkCreateAndroidSurfaceKHR cannot make a Metal surface (create=%p sType=%d window=%p)",
            (void *)createMetal, ci ? (int)ci->sType : -1, (void *)target);
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    VkMetalSurfaceCreateInfoEXT metal{VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT};
    metal.pLayer = (const CAMetalLayer *)target->nativeHandle;
    VkResult result = createMetal(instance, &metal, nullptr, surface);
    if (ci->window && result == VK_SUCCESS)
        sWindowSurfaceCreated = true;
    Log("[vulkan] vkCreateAndroidSurfaceKHR%s -> Metal surface on layer %p (%dx%d) -> %d",
        ci->window ? "" : " (no window given; using the game window)", target->nativeHandle, target->width.load(),
        target->height.load(), (int)result);
    return result;
#else
    auto create = (PFN_vkCreateWin32SurfaceKHR)sGipa(instance, "vkCreateWin32SurfaceKHR");
    GameWindow *window = ci && ci->window ? ci->window : MainGameWindow();
    if (!create || !ci || ci->sType != kAndroidSurfaceCreateInfo || !window || !window->nativeHandle) {
        Log("[vulkan] vkCreateAndroidSurfaceKHR cannot make a Win32 surface (create=%p sType=%d window=%p)",
            (void *)create, ci ? (int)ci->sType : -1, (void *)window);
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    VkWin32SurfaceCreateInfoKHR win32{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    win32.hinstance = GetModuleHandleW(nullptr);
    win32.hwnd = (HWND)window->nativeHandle;
    VkResult r = create(instance, &win32, nullptr, surface);
    if (ci->window && r == VK_SUCCESS)
        sWindowSurfaceCreated = true;
    Log("[vulkan] vkCreateAndroidSurfaceKHR%s -> Win32 surface on %p (%dx%d) -> %d",
        ci->window ? "" : " (no window given; using the game window)", win32.hwnd, window->width.load(),
        window->height.load(), (int)r);
    return r;
#endif
}

extern "C" SYSV VkResult nwvk_vkCreateDebugUtilsMessengerEXT(VkInstance, const void *, const VkAllocationCallbacks *,
                                                             uint64_t *out) {
    *out = sFakeHandles++;
    return VK_SUCCESS;
}
extern "C" SYSV VkResult nwvk_vkCreateDebugReportCallbackEXT(VkInstance, const void *, const VkAllocationCallbacks *,
                                                             uint64_t *out) {
    *out = sFakeHandles++;
    return VK_SUCCESS;
}
extern "C" SYSV void nwvk_DebugNoop() {}

namespace {
#ifdef __linux__
PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR sSurfaceCapabilities = nullptr;

SYSV VkResult SurfaceCapabilities(VkPhysicalDevice device, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR *caps) {
    VkResult result = sSurfaceCapabilities(device, surface, caps);
    // Wayland lets the application choose the extent. Android clients expect a concrete size.
    if (result == VK_SUCCESS && caps->currentExtent.width == UINT32_MAX) {
        GameWindow *window = MainGameWindow();
        caps->currentExtent.width = std::clamp<uint32_t>(GameWindowWidth(window), caps->minImageExtent.width,
                                                        caps->maxImageExtent.width);
        caps->currentExtent.height = std::clamp<uint32_t>(GameWindowHeight(window), caps->minImageExtent.height,
                                                         caps->maxImageExtent.height);
    }
    return result;
}
#endif
PFN_vkCreateSwapchainKHR sCreateSwapchain = nullptr;
PFN_vkQueuePresentKHR sQueuePresent = nullptr;
PFN_vkAcquireNextImageKHR sAcquireNextImage = nullptr;
std::atomic<long> sPresents{0};
}

extern "C" SYSV VkResult nwvk_Logged_vkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR *ci,
                                                   const VkAllocationCallbacks *, VkSwapchainKHR *out) {
    VkResult r = sCreateSwapchain(device, ci, nullptr, out);
    Log("[vulkan] vkCreateSwapchainKHR %ux%u images %u format %d present mode %d transform 0x%x alpha 0x%x -> %d",
        ci->imageExtent.width, ci->imageExtent.height, ci->minImageCount, (int)ci->imageFormat, (int)ci->presentMode,
        (unsigned)ci->preTransform, (unsigned)ci->compositeAlpha, (int)r);
    return r;
}

extern "C" SYSV VkResult nwvk_Logged_vkAcquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout,
                                                    VkSemaphore semaphore, VkFence fence, uint32_t *index) {
    static std::atomic<long> calls{0};
    long n = ++calls;
    VkResult r = sAcquireNextImage(device, swapchain, timeout, semaphore, fence, index);
    if (n <= 3 || r != VK_SUCCESS)
        Log("[vulkan] vkAcquireNextImageKHR #%ld -> %d", n, (int)r);
    return r;
}

extern "C" SYSV VkResult nwvk_Logged_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info) {
    VkResult r = sQueuePresent(queue, info);
    long n = ++sPresents;
    if (n <= 3 || n % 600 == 0 || r != VK_SUCCESS)
        Log("[vulkan] vkQueuePresentKHR #%ld -> %d", n, (int)r);
    if (r == VK_SUCCESS && sWindowSurfaceCreated)
        MarkAppSurfacePresented();
    return r;
}

namespace NoobWarrior::Android {

void *OpenVulkan() {
    static std::once_flag once;
    static void *handle = nullptr;
    std::call_once(once, [] {
#ifdef __linux__
        if (getenv("NW_GLES"))
            Log("[vulkan] ANGLE is unavailable on Linux, using Vulkan");
#else
        if (getenv("NW_GLES")) {
            Log("[vulkan] disabled by android.gles; the engine will use GLES");
            return;
        }
#endif
#ifdef _WIN32
        sLoader = LoadLibraryW(L"vulkan-1.dll");
        if (!sLoader) {
            Log("[vulkan] vulkan-1.dll is not installed (error %lu); the engine will use GLES", GetLastError());
            return;
        }
#elif defined(__linux__)
        sLoader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!sLoader) {
            Log("[vulkan] loader unavailable: %s", dlerror());
            return;
        }
#else
        const std::filesystem::path dir = ExecutableDir();
        const std::filesystem::path icd = dir / "kosmickrisp_icd.json";
        std::error_code ec;
        if (!getenv("VK_DRIVER_FILES") && !getenv("VK_ICD_FILENAMES") && std::filesystem::exists(icd, ec))
            setenv("VK_DRIVER_FILES", icd.c_str(), 1);
        sLoader = dlopen((dir / "libvulkan.1.dylib").c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!sLoader)
            sLoader = dlopen("libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
        if (!sLoader) {
            Log("[vulkan] libvulkan.1.dylib could not be loaded (%s)", dlerror());
            return;
        }
        Log("[vulkan] loader from %s, drivers from %s", dir.c_str(),
            getenv("VK_DRIVER_FILES") ? getenv("VK_DRIVER_FILES") : "the default search path");
#endif
        sGipa = (PFN_vkGetInstanceProcAddr)LoaderSymbol("vkGetInstanceProcAddr");
        sGdpa = (PFN_vkGetDeviceProcAddr)LoaderSymbol("vkGetDeviceProcAddr");
        sCreateInstance = (PFN_vkCreateInstance)LoaderSymbol("vkCreateInstance");
        sEnumerateInstanceExtensions =
            (PFN_vkEnumerateInstanceExtensionProperties)LoaderSymbol("vkEnumerateInstanceExtensionProperties");
        if (!sGipa || !sGdpa || !sCreateInstance || !sEnumerateInstanceExtensions || !LoaderHasUsableDevice()) {
            Log("[vulkan] no usable Vulkan device; the engine will use GLES");
            return;
        }

        sHandWritten = {
            {"vkGetInstanceProcAddr", (void *)&nwvk_vkGetInstanceProcAddr},
            {"vkGetDeviceProcAddr", (void *)&nwvk_vkGetDeviceProcAddr},
            {"vkCreateInstance", (void *)&nwvk_vkCreateInstance},
            {"vkEnumerateInstanceExtensionProperties", (void *)&nwvk_vkEnumerateInstanceExtensionProperties},
            {"vkCreateAndroidSurfaceKHR", (void *)&nwvk_vkCreateAndroidSurfaceKHR},
            {"vkCreateDebugUtilsMessengerEXT", (void *)&nwvk_vkCreateDebugUtilsMessengerEXT},
            {"vkDestroyDebugUtilsMessengerEXT", (void *)&nwvk_DebugNoop},
            {"vkSubmitDebugUtilsMessageEXT", (void *)&nwvk_DebugNoop},
            {"vkCreateDebugReportCallbackEXT", (void *)&nwvk_vkCreateDebugReportCallbackEXT},
            {"vkDestroyDebugReportCallbackEXT", (void *)&nwvk_DebugNoop},
            {"vkDebugReportMessageEXT", (void *)&nwvk_DebugNoop},
#ifdef __linux__
            {"vkGetPhysicalDeviceSurfaceCapabilitiesKHR", (void *)&SurfaceCapabilities},
#endif
            {"vkCreateSwapchainKHR", (void *)&nwvk_Logged_vkCreateSwapchainKHR},
            {"vkAcquireNextImageKHR", (void *)&nwvk_Logged_vkAcquireNextImageKHR},
            {"vkQueuePresentKHR", (void *)&nwvk_Logged_vkQueuePresentKHR},
        };
#ifdef __linux__
        sSurfaceCapabilities = (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)LoaderSymbol("vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
#endif
        sCreateSwapchain = (PFN_vkCreateSwapchainKHR)LoaderSymbol("vkCreateSwapchainKHR");
        sAcquireNextImage = (PFN_vkAcquireNextImageKHR)LoaderSymbol("vkAcquireNextImageKHR");
        sQueuePresent = (PFN_vkQueuePresentKHR)LoaderSymbol("vkQueuePresentKHR");
        for (auto &[name, fn] : sHandWritten)
            RegisterSymbol(name.c_str(), fn);
        size_t exported = 0;
        for (size_t i = 0; i < kVulkanThunkCount; i++) {
            const VulkanThunk &t = kVulkanThunks[i];
            sThunks.emplace(t.name, &t);
            if (void *p = LoaderSymbol(t.name)) {
                *t.real = p;
                sExported.insert(t.name);
                RegisterSymbol(t.name, t.thunk);
                exported++;
            }
        }
        Log("[vulkan] serving libvulkan.so from the host loader (%zu thunks, %zu loader exports)", kVulkanThunkCount,
            exported);
        static int sHandle;
        handle = &sHandle;
    });
    return handle;
}

}
