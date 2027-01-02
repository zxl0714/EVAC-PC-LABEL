// Opt-in smoke test for a Linux desktop with SDL3 and Vulkan. No game data.
#define VK_USE_PLATFORM_WAYLAND_KHR
#define VK_USE_PLATFORM_XCB_KHR
#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <rex/ui/surface_gnulinux.h>
#include <X11/Xlib-xcb.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#define CHECK(call) do { if (!(call)) { std::fprintf(stderr, "failed: %s (%s)\n", #call, SDL_GetError()); return 1; } } while (0)
int main(int argc, char** argv) {
  CHECK(argc == 2);
  CHECK(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, argv[1]));
  CHECK(SDL_Init(SDL_INIT_VIDEO));
  const bool wayland = std::strcmp(SDL_GetCurrentVideoDriver(), "wayland") == 0;
  auto* window = SDL_CreateWindow("EVAC Vulkan probe", 240, 144, SDL_WINDOW_HIGH_PIXEL_DENSITY);
  CHECK(window);
  SDL_PumpEvents();
  const auto props = SDL_GetWindowProperties(window);
  const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME,
      wayland ? VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME : VK_KHR_XCB_SURFACE_EXTENSION_NAME};
  VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_1;
  create.pApplicationInfo = &app;
  create.enabledExtensionCount = 2;
  create.ppEnabledExtensionNames = extensions;
  VkInstance instance{};
  CHECK(vkCreateInstance(&create, nullptr, &instance) == VK_SUCCESS);
  VkSurfaceKHR surface{};
  uint32_t width{}, height{};
  if (wayland) {
    rex::ui::WaylandWindowSurface target(window,
        static_cast<wl_display*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr)),
        static_cast<wl_surface*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr)));
    CHECK(target.display() && target.surface() && target.GetSize(width, height));
    VkWaylandSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR};
    info.display = target.display();
    info.surface = target.surface();
    CHECK(vkCreateWaylandSurfaceKHR(instance, &info, nullptr, &surface) == VK_SUCCESS);
  } else {
    auto* display = static_cast<Display*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
    CHECK(display);
    rex::ui::XcbWindowSurface target(XGetXCBConnection(display),
        SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    CHECK(target.GetSize(width, height));
    VkXcbSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR};
    info.connection = target.connection();
    info.window = target.window();
    CHECK(vkCreateXcbSurfaceKHR(instance, &info, nullptr, &surface) == VK_SUCCESS);
  }
  uint32_t count{};
  CHECK(vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count);
  std::vector<VkPhysicalDevice> devices(count);
  CHECK(vkEnumeratePhysicalDevices(instance, &count, devices.data()) == VK_SUCCESS);
  VkPhysicalDevice gpu{};
  uint32_t family{};
  for (auto candidate : devices) {
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
    std::vector<VkQueueFamilyProperties> queues(count);
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, queues.data());
    for (uint32_t i = 0; i < count; ++i) {
      VkBool32 supported{};
      if ((queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
          vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &supported) == VK_SUCCESS && supported) {
        gpu = candidate;
        family = i;
        break;
      }
    }
    if (gpu) break;
  }
  CHECK(gpu);
  const float priority = 1;
  VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  q.queueFamilyIndex = family;
  q.queueCount = 1;
  q.pQueuePriorities = &priority;
  VkDeviceCreateInfo dev{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  dev.queueCreateInfoCount = 1;
  dev.pQueueCreateInfos = &q;
  const char* names[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PRESENT_ID_EXTENSION_NAME,
                         VK_KHR_PRESENT_WAIT_EXTENSION_NAME};
  CHECK(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&count,nullptr)==VK_SUCCESS);
  std::vector<VkExtensionProperties> available(count);
  CHECK(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&count,available.data())==VK_SUCCESS);
  auto has = [&](const char* name) {
    return std::any_of(available.begin(),available.end(),[&](const auto& ext) {
      return std::strcmp(ext.extensionName,name)==0;
    });
  };
  VkPhysicalDevicePresentIdFeaturesKHR id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR};
  VkPhysicalDevicePresentWaitFeaturesKHR wait{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR,&id};
  VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&wait};
  if (has(names[1]) && has(names[2])) vkGetPhysicalDeviceFeatures2(gpu,&query);
  const bool feedback = id.presentId && wait.presentWait;
  dev.enabledExtensionCount = feedback ? 3 : 1;
  dev.ppEnabledExtensionNames = names;
  if (feedback) dev.pNext = &wait;
  VkDevice device{};
  CHECK(vkCreateDevice(gpu, &dev, nullptr, &device) == VK_SUCCESS);
  VkQueue queue{};
  vkGetDeviceQueue(device, family, 0, &queue);
  VkSurfaceCapabilitiesKHR caps{};
  CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps) == VK_SUCCESS);
  CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &count, nullptr) == VK_SUCCESS && count);
  std::vector<VkSurfaceFormatKHR> formats(count);
  CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &count, formats.data()) == VK_SUCCESS);
  VkSwapchainCreateInfoKHR sc{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  sc.surface = surface;
  sc.minImageCount = caps.minImageCount;
  sc.imageFormat = formats[0].format;
  sc.imageColorSpace = formats[0].colorSpace;
  sc.imageExtent = caps.currentExtent.width == UINT32_MAX ? VkExtent2D{width,height} : caps.currentExtent;
  sc.imageArrayLayers = 1;
  sc.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  CHECK((caps.supportedUsageFlags & sc.imageUsage) == sc.imageUsage);
  sc.preTransform = caps.currentTransform;
  sc.compositeAlpha = VkCompositeAlphaFlagBitsKHR(caps.supportedCompositeAlpha & -caps.supportedCompositeAlpha);
  sc.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  VkSwapchainKHR chain{};
  CHECK(vkCreateSwapchainKHR(device, &sc, nullptr, &chain) == VK_SUCCESS);
  CHECK(vkGetSwapchainImagesKHR(device, chain, &count, nullptr) == VK_SUCCESS && count);
  std::vector<VkImage> images(count);
  CHECK(vkGetSwapchainImagesKHR(device, chain, &count, images.data()) == VK_SUCCESS);
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence{};
  CHECK(vkCreateFence(device, &fi, nullptr, &fence) == VK_SUCCESS);
  uint32_t index{};
  CHECK(vkAcquireNextImageKHR(device, chain, 1000000000, VK_NULL_HANDLE, fence, &index) == VK_SUCCESS);
  CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, 1000000000) == VK_SUCCESS);
  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool_info.queueFamilyIndex = family;
  VkCommandPool pool{};
  CHECK(vkCreateCommandPool(device, &pool_info, nullptr, &pool) == VK_SUCCESS);
  VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  alloc.commandPool = pool;
  alloc.commandBufferCount = 1;
  VkCommandBuffer cmd{};
  CHECK(vkAllocateCommandBuffers(device, &alloc, &cmd) == VK_SUCCESS);
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
  VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = images[index];
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
  VkClearColorValue color{{0.04f,0.16f,0.1f,1.f}};
  vkCmdClearColorImage(cmd,barrier.image,barrier.newLayout,&color,1,&barrier.subresourceRange);
  barrier.oldLayout = barrier.newLayout;
  barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  barrier.srcAccessMask = barrier.dstAccessMask;
  barrier.dstAccessMask = 0;
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&barrier);
  CHECK(vkEndCommandBuffer(cmd) == VK_SUCCESS);
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  CHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE) == VK_SUCCESS);
  CHECK(vkQueueWaitIdle(queue) == VK_SUCCESS);
  VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  present.swapchainCount = 1;
  present.pSwapchains = &chain;
  present.pImageIndices = &index;
  const uint64_t frame = 1;
  VkPresentIdKHR token{VK_STRUCTURE_TYPE_PRESENT_ID_KHR,nullptr,1,&frame};
  if (feedback) present.pNext = &token;
  CHECK(vkQueuePresentKHR(queue,&present) == VK_SUCCESS);
  if (feedback) {
    auto shown = reinterpret_cast<PFN_vkWaitForPresentKHR>(vkGetDeviceProcAddr(device,"vkWaitForPresentKHR"));
    CHECK(shown && shown(device,chain,frame,1000000000)==VK_SUCCESS);
  }
  std::printf("present_wait=%s ",feedback ? "verified" : "unsupported");
  CHECK(vkDeviceWaitIdle(device) == VK_SUCCESS);
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(gpu,&properties);
  std::printf("%s %ux%u %s presented\n", SDL_GetCurrentVideoDriver(),width,height,properties.deviceName);
  vkDestroyCommandPool(device,pool,nullptr);
  vkDestroyFence(device,fence,nullptr);
  vkDestroySwapchainKHR(device,chain,nullptr);
  vkDestroyDevice(device,nullptr);
  vkDestroySurfaceKHR(instance,surface,nullptr);
  vkDestroyInstance(instance,nullptr);
  SDL_DestroyWindow(window);
  SDL_Quit();
}
