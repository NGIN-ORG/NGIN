#include <NGIN/Graphics/Backend/Vulkan.hpp>

#include "VulkanInternal.hpp"

#include <cstdio>

namespace NGIN::Graphics::Vulkan::Detail
{
    Context::~Context()
    {
        if (device)
        {
            // Public device retirement guarantees no recorded work is pending.
            for (auto sampler : samplers)
                vkDestroySampler(device, sampler, nullptr);
            for (const auto& sampler : customSamplers)
                vkDestroySampler(device, sampler.handle, nullptr);
            for (const auto& queue : queues)
                vkDestroySemaphore(device, queue.timeline, nullptr);
            while (freeArenas)
            {
                auto head = std::move(freeArenas);
                freeArenas = std::move(head->next);
            }
            vkDestroyPipelineCache(device, cache, nullptr);
            pool.Clear();
            vkDestroyDevice(device, nullptr);
        }
        if (messenger)
        {
            auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            destroy(instance, messenger, nullptr);
        }
        if (instance)
            vkDestroyInstance(instance, nullptr);
    }

    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void* user)
    {
        if (auto callback = static_cast<Context*>(user)->diagnostic)
            callback(bool(severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT), data->pMessage);
        const auto* kind = severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? "error" : "warning";
        std::fprintf(stderr, "Vulkan validation %s: %s\n", kind, data->pMessage);
        return VK_FALSE;
    }

    static auto CreateInstance(Context& context, const DeviceDesc& desc) -> Result<void>
    {
        auto app = Structure<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        app.pApplicationName = "NGIN.Graphics";
        app.apiVersion = VK_API_VERSION_1_3;
        auto create = Structure<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        create.pApplicationInfo = &app;

        const char* layer = "VK_LAYER_KHRONOS_validation";
        std::vector<const char*> extensions;
        if (desc.presentation)
            if (auto result = AddSurfaceExtensions(context, extensions); !result)
                return result;
        const auto sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
        auto features = Structure<VkValidationFeaturesEXT>(VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT);
        auto debug = Structure<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
        if (desc.validation)
        {
            context.diagnostic = desc.diagnostic;
            debug.pUserData = &context;
            debug.pfnUserCallback = DebugMessage;
            debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            features.enabledValidationFeatureCount = 1;
            features.pEnabledValidationFeatures = &sync;
            features.pNext = &debug;
            create.enabledLayerCount = 1;
            create.ppEnabledLayerNames = &layer;
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
            create.pNext = &features;
        }
        create.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        create.ppEnabledExtensionNames = extensions.data();
        const auto status = CreateHandle(context.instance, vkCreateInstance, &create, nullptr);
        if (status != VK_SUCCESS)
            return Failure(desc.validation ? "vkCreateInstance with VK_LAYER_KHRONOS_validation and synchronization validation" :
                                        "vkCreateInstance", status);
        if (desc.validation)
        {
            auto make = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(context.instance, "vkCreateDebugUtilsMessengerEXT"));
            if (!make)
                return Failure("vkCreateDebugUtilsMessengerEXT", VK_ERROR_EXTENSION_NOT_PRESENT);
            return Checked("vkCreateDebugUtilsMessengerEXT", CreateHandle(context.messenger, make, context.instance, &debug, nullptr));
        }
        return {};
    }

    static auto SelectAdapter(Context& context, const DeviceDesc& desc) -> Result<uint32_t>
    {
        uint32_t count{};
        if (auto status = vkEnumeratePhysicalDevices(context.instance, &count, nullptr); status != VK_SUCCESS)
            return Failure("vkEnumeratePhysicalDevices", status);
        if (!count)
            return std::unexpected(Error{ErrorCode::Unavailable, "Vulkan loader found no adapters"});
        std::vector<VkPhysicalDevice> adapters(count);
        if (auto status = vkEnumeratePhysicalDevices(context.instance, &count, adapters.data()); status != VK_SUCCESS)
            return Failure("vkEnumeratePhysicalDevices", status);
        adapters.resize(count);

        int best = -1;
        uint32_t queueCount{};
        for (auto physical : adapters)
        {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(physical, &properties);
            const auto type = properties.deviceType;
            const bool software = type == VK_PHYSICAL_DEVICE_TYPE_CPU;
            if (properties.apiVersion < VK_API_VERSION_1_3 || (software && !desc.allowSoftware))
                continue;
            auto core = Structure<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            auto v12 = Structure<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
            auto v13 = Structure<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
            core.pNext = &v12;
            v12.pNext = &v13;
            auto maintenance = Structure<VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT>(
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT);
            if (desc.presentation)
                v13.pNext = &maintenance;
            vkGetPhysicalDeviceFeatures2(physical, &core);
            if (desc.presentation && !maintenance.swapchainMaintenance1)
                continue;
            if (!core.features.drawIndirectFirstInstance || !core.features.multiDrawIndirect ||
                !v12.drawIndirectCount || !v12.timelineSemaphore || !v13.dynamicRendering || !v13.synchronization2 || !v13.maintenance4)
                continue;

            uint32_t families{};
            vkGetPhysicalDeviceQueueFamilyProperties(physical, &families, nullptr);
            std::vector<VkQueueFamilyProperties> queues(families);
            vkGetPhysicalDeviceQueueFamilyProperties(physical, &families, queues.data());
            for (uint32_t i = 0; i < families; ++i)
            {
                // All selected queues can execute every role. Exclusive resources
                // stay in this family, even when submissions overlap on two queues.
                constexpr VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if ((queues[i].queueFlags & required) != required)
                    continue;
                const auto n = std::min(3u, queues[i].queueCount);
                const int score = (software ? 0 : type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 20 : 10) + static_cast<int>(n);
                if (score <= best)
                    continue;
                best = score;
                queueCount = n;
                context.physical = physical;
                context.properties = properties;
                context.family = i;
                context.info = {Api::Vulkan, properties.deviceName, software, properties.limits.maxDrawIndirectCount,
                                {0, n > 1 ? 1u : 0u, n > 2 ? 2u : 0u}};
                auto driver = Structure<VkPhysicalDeviceDriverProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES);
                auto details = Structure<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
                details.pNext = &driver;
                vkGetPhysicalDeviceProperties2(physical, &details);
                context.info.driver = std::string(driver.driverName) + " " + driver.driverInfo;
                context.info.vendorId = properties.vendorID;
                context.info.deviceId = properties.deviceID;
                const auto& limits = properties.limits;
                context.info.maxTextureWidth = std::min(limits.maxImageDimension2D, limits.maxFramebufferWidth);
                context.info.maxTextureLayers = limits.maxImageArrayLayers;
                context.info.maxAnisotropy = core.features.samplerAnisotropy ?
                    std::min(16u, static_cast<uint32_t>(limits.maxSamplerAnisotropy)) : 1u;
                context.info.bcTextures = core.features.textureCompressionBC;
                context.info.maxColorAttachments = std::min(MaxColorAttachments, limits.maxColorAttachments);
                context.info.independentBlend = core.features.independentBlend;
                context.info.maxStorageTextures = std::min(limits.maxPerStageDescriptorStorageImages,
                                                           limits.maxDescriptorSetStorageImages);
                context.info.maxTextureHeight = std::min(limits.maxImageDimension2D, limits.maxFramebufferHeight);
                context.info.graphicsTimestampValidBits = queues[i].timestampValidBits;
                if (queues[i].timestampValidBits)
                    context.info.graphicsTimestampPeriodNs = limits.timestampPeriod;
                context.info.gpuTimestamps = queues[i].timestampValidBits > 0 && limits.timestampPeriod > 0;
                context.shaderDemote = v13.shaderDemoteToHelperInvocation;
                context.extendedDescriptors = v12.descriptorBindingSampledImageUpdateAfterBind;
                if (v12.shaderSampledImageArrayNonUniformIndexing && core.features.shaderSampledImageArrayDynamicIndexing)
                {
                    context.info.maxSampledTextures = std::min({limits.maxPerStageDescriptorSampledImages,
                        limits.maxDescriptorSetSampledImages, limits.maxPerStageResources - 1});
                }
            }
        }
        if (!context.physical)
        {
            std::string reason = "No eligible Vulkan 1.3 adapter with graphics+compute queues, timeline semaphores, "
                                 "dynamic rendering, synchronization2, maintenance4 and counted multi-draw indirect";
            if (desc.presentation)
                reason += ", VK_EXT_swapchain_maintenance1 for present retirement";
            if (!desc.allowSoftware)
                reason += " (software devices disabled)";
            return std::unexpected(Error{ErrorCode::Unavailable, std::move(reason)});
        }
        return queueCount;
    }

    auto VulkanBackend::Initialize(const DeviceDesc& desc) -> Result<void>
    {
        auto& context = *m_context;
        if (auto instance = CreateInstance(context, desc); !instance)
            return instance;
        const auto count = SelectAdapter(context, desc);
        if (!count)
            return std::unexpected(count.error());
        auto limits = Structure<VkPhysicalDeviceVulkan13Properties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES);
        auto properties = Structure<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
        properties.pNext = &limits;
        context.descriptorLimits = Structure<VkPhysicalDeviceVulkan12Properties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES);
        limits.pNext = &context.descriptorLimits;
        vkGetPhysicalDeviceProperties2(context.physical, &properties);
        context.maxBufferSize = limits.maxBufferSize;
        if (context.extendedDescriptors && context.info.maxSampledTextures > 1)
        {
            const auto& wide = context.descriptorLimits;
            const auto limit = std::min({wide.maxPerStageDescriptorUpdateAfterBindSampledImages,
                wide.maxDescriptorSetUpdateAfterBindSampledImages, wide.maxPerStageUpdateAfterBindResources - 1,
                wide.maxUpdateAfterBindDescriptorsInAllPools - 1});
            context.info.maxSampledTextures = std::max(context.info.maxSampledTextures, limit);
        }
        const float priorities[] = {1, 1, 1};
        auto queues = Structure<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        queues.queueFamilyIndex = context.family;
        queues.queueCount = *count;
        queues.pQueuePriorities = priorities;

        VkPhysicalDeviceFeatures features{};
        features.multiDrawIndirect = true;
        features.drawIndirectFirstInstance = true;
        features.samplerAnisotropy = context.info.maxAnisotropy > 1;
        features.textureCompressionBC = context.info.bcTextures;
        features.independentBlend = context.info.independentBlend;
        auto v12 = Structure<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
        auto v13 = Structure<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
        features.shaderSampledImageArrayDynamicIndexing = context.info.maxSampledTextures > 1;
        v12.shaderSampledImageArrayNonUniformIndexing = context.info.maxSampledTextures > 1;
        v12.descriptorBindingSampledImageUpdateAfterBind = context.extendedDescriptors;
        v12.drawIndirectCount = true;
        v12.timelineSemaphore = true;
        v12.pNext = &v13;
        v13.dynamicRendering = true;
        v13.synchronization2 = true;
        v13.shaderDemoteToHelperInvocation = context.shaderDemote;
        v13.maintenance4 = true; // LocalSizeId in Vulkan 1.3 compute shaders
        auto create = Structure<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        auto maintenance = Structure<VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT);
        uint32_t extensionCount{};
        if (auto status = vkEnumerateDeviceExtensionProperties(context.physical, nullptr, &extensionCount, nullptr);
            status != VK_SUCCESS)
            return Failure("vkEnumerateDeviceExtensionProperties", status);
        std::vector<VkExtensionProperties> available(extensionCount);
        if (auto status = vkEnumerateDeviceExtensionProperties(context.physical, nullptr, &extensionCount, available.data());
            status != VK_SUCCESS)
            return Failure("vkEnumerateDeviceExtensionProperties", status);
        std::vector<const char*> extensions;
        const auto has = [&](const char* name) {
            return std::ranges::any_of(available, [&](const auto& extension) {
                return std::strcmp(extension.extensionName, name) == 0;
            });
        };
        auto ray = Structure<VkPhysicalDeviceRayQueryFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
        auto acceleration = Structure<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
        auto addresses = Structure<VkPhysicalDeviceBufferDeviceAddressFeatures>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES);
        if (has(VK_KHR_RAY_QUERY_EXTENSION_NAME) && has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME))
        {
            auto supported = Structure<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            supported.pNext = &ray;
            ray.pNext = &acceleration;
            acceleration.pNext = &addresses;
            vkGetPhysicalDeviceFeatures2(context.physical, &supported);
        }
        context.info.nativeRayQuery = ray.rayQuery && acceleration.accelerationStructure;
        auto mesh = Structure<VkPhysicalDeviceMeshShaderFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT);
        if (has(VK_EXT_MESH_SHADER_EXTENSION_NAME))
        {
            auto supported = Structure<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            supported.pNext = &mesh;
            vkGetPhysicalDeviceFeatures2(context.physical, &supported);
        }
        context.info.nativeMeshShader = mesh.meshShader != VK_FALSE;
        context.info.nativeTaskShader = mesh.taskShader != VK_FALSE;
        auto enableMesh = Structure<VkPhysicalDeviceMeshShaderFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT);
        if (mesh.meshShader)
        {
            auto limits = Structure<VkPhysicalDeviceMeshShaderPropertiesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT);
            auto properties = Structure<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
            properties.pNext = &limits;
            vkGetPhysicalDeviceProperties2(context.physical, &properties);
            auto& info = context.info;
            info.meshLimits = {std::to_array(limits.maxMeshWorkGroupCount), limits.maxMeshWorkGroupTotalCount,
                               std::to_array(limits.maxMeshWorkGroupSize), limits.maxMeshWorkGroupInvocations};
            info.maxMeshVertices = limits.maxMeshOutputVertices;
            info.maxMeshPrimitives = limits.maxMeshOutputPrimitives;
            if (mesh.taskShader)
            {
                info.taskLimits = {std::to_array(limits.maxTaskWorkGroupCount), limits.maxTaskWorkGroupTotalCount,
                                   std::to_array(limits.maxTaskWorkGroupSize), limits.maxTaskWorkGroupInvocations};
                info.maxTaskPayloadBytes = limits.maxTaskPayloadSize;
            }
            enableMesh.meshShader = VK_TRUE;
            enableMesh.taskShader = mesh.taskShader;
            v13.pNext = &enableMesh;
            extensions.push_back(VK_EXT_MESH_SHADER_EXTENSION_NAME);
        }
        bool enableRays = false;
        if (ray.rayQuery && acceleration.accelerationStructure && addresses.bufferDeviceAddress &&
            has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME))
        {
            auto& limits = context.accelerationLimits;
            limits.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
            auto properties = Structure<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
            properties.pNext = &limits;
            vkGetPhysicalDeviceProperties2(context.physical, &properties);
            VkFormatProperties format{};
            vkGetPhysicalDeviceFormatProperties(context.physical, VK_FORMAT_R32G32B32_SFLOAT, &format);
            if ((format.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR) &&
                limits.maxPerStageDescriptorAccelerationStructures && limits.maxDescriptorSetAccelerationStructures)
            {
                v12.bufferDeviceAddress = VK_TRUE;
                acceleration = Structure<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(
                    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
                acceleration.accelerationStructure = VK_TRUE;
                acceleration.pNext = v13.pNext;
                ray.pNext = &acceleration;
                v13.pNext = &ray;
                extensions.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
                extensions.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
                extensions.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
                enableRays = true;
            }
        }
        context.memoryBudget = has(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        if (context.memoryBudget)
            extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        if (desc.presentation)
        {
            maintenance.swapchainMaintenance1 = VK_TRUE;
            maintenance.pNext = v13.pNext;
            v13.pNext = &maintenance;
            extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
            extensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
        }
        create.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        create.ppEnabledExtensionNames = extensions.data();
        create.pNext = &v12;
        create.pEnabledFeatures = &features;
        create.queueCreateInfoCount = 1;
        create.pQueueCreateInfos = &queues;
        if (auto status = CreateHandle(context.device, vkCreateDevice, context.physical, &create, nullptr); status != VK_SUCCESS)
            return Failure("vkCreateDevice", status);
        if (enableRays)
        {
            context.createAcceleration = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
                vkGetDeviceProcAddr(context.device, "vkCreateAccelerationStructureKHR"));
            context.destroyAcceleration = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
                vkGetDeviceProcAddr(context.device, "vkDestroyAccelerationStructureKHR"));
            context.accelerationSizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
                vkGetDeviceProcAddr(context.device, "vkGetAccelerationStructureBuildSizesKHR"));
            context.accelerationAddress = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
                vkGetDeviceProcAddr(context.device, "vkGetAccelerationStructureDeviceAddressKHR"));
            context.buildAcceleration = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
                vkGetDeviceProcAddr(context.device, "vkCmdBuildAccelerationStructuresKHR"));
            context.info.rayQueries = context.createAcceleration && context.destroyAcceleration &&
                context.accelerationSizes && context.accelerationAddress && context.buildAcceleration;
        }
        if (enableMesh.meshShader)
        {
            context.drawMesh = reinterpret_cast<PFN_vkCmdDrawMeshTasksEXT>(
                vkGetDeviceProcAddr(context.device, "vkCmdDrawMeshTasksEXT"));
            context.drawMeshIndirectCount = reinterpret_cast<PFN_vkCmdDrawMeshTasksIndirectCountEXT>(
                vkGetDeviceProcAddr(context.device, "vkCmdDrawMeshTasksIndirectCountEXT"));
            context.info.meshShaders = context.drawMesh && context.drawMeshIndirectCount;
            context.info.taskShaders = context.info.meshShaders && enableMesh.taskShader;
        }
        if (desc.validation)
            context.setName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
                vkGetDeviceProcAddr(context.device, "vkSetDebugUtilsObjectNameEXT"));
        context.pool.Initialize(context.physical, context.device, context.properties.limits.nonCoherentAtomSize);
        if (auto result = CreateCache(desc.pipelineCache); !result)
            return result;

        auto type = Structure<VkSemaphoreTypeCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO);
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        auto semaphore = Structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        semaphore.pNext = &type;
        for (uint32_t i = 0; i < *count; ++i)
        {
            auto& queue = context.queues[i];
            vkGetDeviceQueue(context.device, context.family, i, &queue.handle);
            constexpr std::array names{"Graphics", "Compute", "Transfer"};
            context.Name(VK_OBJECT_TYPE_QUEUE, queue.handle, names[i]);
            if (auto status = CreateHandle(queue.timeline, vkCreateSemaphore, context.device, &semaphore, nullptr); status != VK_SUCCESS)
                return Failure("vkCreateSemaphore", status);
        }

        for (auto filter : {Filter::Nearest, Filter::Linear})
        {
            auto sampler = context.Sampler(filter, {});
            if (!sampler) return std::unexpected(sampler.error());
            context.samplers[static_cast<std::size_t>(filter)] = *sampler;
        }
        return {};
    }

    auto Context::Sampler(Filter filter, const Sampling& options) -> Result<VkSampler>
    {
        const auto standard = samplers[static_cast<std::size_t>(filter)];
        if (standard && options == Sampling{}) return standard;
        // Immutable samplers are shared across recorders. Bound the cache over the device lifetime.
        std::lock_guard lock(samplerMutex);
        for (const auto& item : customSamplers)
            if (item.filter == filter && item.options == options) return item.handle;
        if (customSamplers.size() >= 256)
            return std::unexpected(Error{ErrorCode::Unsupported, "Vulkan sampler cache exhausted"});
        const bool linear = filter == Filter::Linear;
        auto sampler = Structure<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        sampler.magFilter = sampler.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sampler.mipmapMode = linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW =
            options.repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.anisotropyEnable = options.maxAnisotropy > 1;
        sampler.maxAnisotropy = static_cast<float>(options.maxAnisotropy);
        sampler.minLod = options.minLod;
        sampler.maxLod = options.maxLod;
        VkSampler handle{};
        if (auto status = CreateHandle(handle, vkCreateSampler, device, &sampler, nullptr); status != VK_SUCCESS)
            return Failure("vkCreateSampler", status);
        if (options != Sampling{}) customSamplers.push_back({filter, options, handle});
        return handle;
    }

    auto VulkanBackend::Budget() const -> MemoryBudget
    {
        if (!m_context->memoryBudget)
            return {};
        auto budget = Structure<VkPhysicalDeviceMemoryBudgetPropertiesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT);
        auto properties = Structure<VkPhysicalDeviceMemoryProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2);
        properties.pNext = &budget;
        vkGetPhysicalDeviceMemoryProperties2(m_context->physical, &properties);
        MemoryBudget result{};
        for (uint32_t i = 0; i < properties.memoryProperties.memoryHeapCount; ++i)
        {
            if (properties.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            {
                result.available = true;
                result.usage += budget.heapUsage[i];
                result.budget += budget.heapBudget[i];
            }
        }
        return result;
    }

    auto VulkanBackend::CreateBuffer(const BufferDesc& desc) -> Result<NativePtr>
    {
        if (desc.size > m_context->maxBufferSize)
            return std::unexpected(Error{ErrorCode::Unsupported, "Buffer size exceeds Vulkan maxBufferSize"});
        auto buffer = std::make_unique<Buffer>(m_context);
        buffer->size = desc.size;
        auto create = Structure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        create.size = desc.size;
        create.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (desc.memory == Memory::Device)
            create.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        if (const auto status = CreateHandle(buffer->handle, vkCreateBuffer, m_context->device, &create, nullptr); status != VK_SUCCESS)
            return Failure("vkCreateBuffer", status);
        const auto required = desc.memory == Memory::Device ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        VkMemoryPropertyFlags preferred{};
        if (desc.memory != Memory::Device)
            preferred |= VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (desc.memory == Memory::Readback)
            preferred |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        if (const auto status = m_context->pool.Bind(buffer->allocation, buffer->handle, VK_NULL_HANDLE, required, preferred);
            status != VK_SUCCESS)
            return Failure("Vulkan buffer memory allocation", status);
        m_context->Name(VK_OBJECT_TYPE_BUFFER, buffer->handle, desc.label);
        return buffer;
    }

    auto VulkanBackend::CreateTexture(const TextureDesc& desc) -> Result<NativePtr>
    {
        auto views = CreateTextureSet(desc, 1, 1);
        if (!views) return std::unexpected(views.error());
        return std::move(views->front());
    }

    auto VulkanBackend::CreateTextureSet(const TextureDesc& desc, uint32_t mips, uint32_t layers)
        -> Result<std::vector<NativePtr>>
    {
        auto texture = std::make_unique<Texture>(m_context);
        auto create = Structure<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        create.imageType = VK_IMAGE_TYPE_2D;
        create.format = NativeFormat(desc.format);
        create.extent = {desc.width, desc.height, 1};
        create.mipLevels = mips;
        create.arrayLayers = layers;
        create.samples = VK_SAMPLE_COUNT_1_BIT;
        create.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        if (desc.storage) create.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        if (desc.format == Format::D32Float)
            create.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        else
        {
            create.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            if (!IsCompressed(desc.format)) create.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        }
        VkImageFormatProperties support{};
        if (const auto status = vkGetPhysicalDeviceImageFormatProperties(m_context->physical, create.format, create.imageType,
                            create.tiling, create.usage, create.flags, &support); status != VK_SUCCESS)
            return Failure("vkGetPhysicalDeviceImageFormatProperties", status);
        if (desc.width > support.maxExtent.width || desc.height > support.maxExtent.height ||
            mips > support.maxMipLevels || layers > support.maxArrayLayers)
            return std::unexpected(Error{ErrorCode::Unsupported, "Texture dimensions exceed Vulkan format limits"});
        if (const auto status = CreateHandle(texture->handle, vkCreateImage, m_context->device, &create, nullptr); status != VK_SUCCESS)
            return Failure("vkCreateImage", status);
        if (const auto status = m_context->pool.Bind(texture->allocation, VK_NULL_HANDLE, texture->handle,
                                                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); status != VK_SUCCESS)
            return Failure("Vulkan image memory allocation", status);
        auto view = Structure<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        view.image = texture->handle;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = create.format;
        view.subresourceRange = ImageRange(desc.format);
        m_context->Name(VK_OBJECT_TYPE_IMAGE, texture->handle, desc.label);
        // A single-level image owns its view directly. Views of a larger image pin the allocation together.
        std::shared_ptr<Texture> storage;
        if (mips > 1 || layers > 1) storage = std::move(texture);
        std::vector<NativePtr> views;
        views.reserve(std::size_t(mips) * layers);
        for (uint32_t layer = 0; layer < layers; ++layer)
            for (uint32_t mip = 0; mip < mips; ++mip)
            {
                if (storage)
                {
                    texture = std::make_unique<Texture>(m_context);
                    texture->storage = storage;
                    texture->handle = storage->handle;
                }
                texture->extent = {std::max(1u, desc.width >> mip), std::max(1u, desc.height >> mip)};
                texture->format = desc.format;
                view.subresourceRange.baseMipLevel = texture->mip = mip;
                view.subresourceRange.baseArrayLayer = texture->layer = layer;
                view.subresourceRange.levelCount = 1;
                if (const auto status = CreateHandle(texture->view, vkCreateImageView, m_context->device, &view, nullptr);
                    status != VK_SUCCESS)
                    return Failure("vkCreateImageView", status);
                if (mips - mip > 1)
                {
                    view.subresourceRange.levelCount = mips - mip;
                    if (const auto status = CreateHandle(texture->mipChain, vkCreateImageView, m_context->device, &view, nullptr);
                        status != VK_SUCCESS)
                        return Failure("vkCreateImageView for mip chain", status);
                }
                views.push_back(std::move(texture));
            }
        return views;
    }

    auto VulkanBackend::Write(NativeResource& object, uint64_t offset, std::span<const std::byte> bytes) -> Result<void>
    {
        auto& allocation = static_cast<Buffer&>(object).allocation;
        std::memcpy(allocation.Data() + offset, bytes.data(), bytes.size());
        return Checked("vkFlushMappedMemoryRanges", allocation.Synchronize(true));
    }

    auto VulkanBackend::Read(NativeResource& object, uint64_t offset, std::span<std::byte> bytes) -> Result<void>
    {
        const auto& allocation = static_cast<Buffer&>(object).allocation;
        if (auto status = allocation.Synchronize(false); status != VK_SUCCESS)
            return Failure("vkInvalidateMappedMemoryRanges", status);
        std::memcpy(bytes.data(), allocation.Data() + offset, bytes.size());
        return {};
    }

    auto VulkanBackend::Completed(uint32_t queue) -> Result<uint64_t>
    {
        uint64_t value{};
        const auto status = vkGetSemaphoreCounterValue(m_context->device, m_context->queues[queue].timeline, &value);
        if (status != VK_SUCCESS)
            return Failure("vkGetSemaphoreCounterValue", status);
        return value;
    }

    auto VulkanBackend::Wait(uint32_t queue, uint64_t value) -> Result<void>
    {
        auto wait = Structure<VkSemaphoreWaitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO);
        wait.semaphoreCount = 1;
        wait.pSemaphores = &m_context->queues[queue].timeline;
        wait.pValues = &value;
        return Checked("vkWaitSemaphores", vkWaitSemaphores(m_context->device, &wait, UINT64_MAX));
    }
}

namespace NGIN::Graphics::Vulkan
{
    auto CreateDevice(const DeviceDesc& desc) -> Result<std::unique_ptr<Device>>
    {
        auto backend = std::make_unique<Detail::VulkanBackend>();
        if (auto status = backend->Initialize(desc); !status)
            return std::unexpected(status.error());
        return std::make_unique<Device>(std::move(backend));
    }
}
