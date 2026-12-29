#pragma once

#include <NGIN/Graphics/Backend.hpp>

#include "Memory.hpp"

#include <array>
#include <cstring>
#include <limits>
#include <shared_mutex>
#include <type_traits>

namespace NGIN::Graphics::Vulkan::Detail
{
    inline auto Failure(const char* operation, VkResult status) -> std::unexpected<Error>
    {
        ErrorCode code = ErrorCode::BackendFailure;
        switch (status)
        {
        case VK_ERROR_OUT_OF_HOST_MEMORY:
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        case VK_ERROR_OUT_OF_POOL_MEMORY:
        case VK_ERROR_FRAGMENTED_POOL:
        case VK_ERROR_FRAGMENTATION:
            code = ErrorCode::OutOfMemory;
            break;
        case VK_ERROR_DEVICE_LOST:
            code = ErrorCode::DeviceLost;
            break;
        case VK_ERROR_FEATURE_NOT_PRESENT:
        case VK_ERROR_INCOMPATIBLE_DRIVER:
        case VK_ERROR_EXTENSION_NOT_PRESENT:
        case VK_ERROR_LAYER_NOT_PRESENT:
        case VK_ERROR_FORMAT_NOT_SUPPORTED:
            code = ErrorCode::Unsupported;
            break;
        case VK_ERROR_OUT_OF_DATE_KHR:
        case VK_ERROR_SURFACE_LOST_KHR:
            code = ErrorCode::SurfaceChanged;
            break;
        case VK_TIMEOUT:
            code = ErrorCode::Timeout;
            break;
        default:
            break;
        }
        return std::unexpected(Error{code, std::string(operation) + " failed (VkResult " + std::to_string(status) + ")", status});
    }

    inline auto Checked(const char* operation, VkResult status) -> Result<void>
    {
        if (status != VK_SUCCESS)
            return Failure(operation, status);
        return {};
    }

    constexpr auto NativeFormat(Format format) -> VkFormat
    {
        switch (format)
        {
        case Format::NoColor: return VK_FORMAT_UNDEFINED;
        case Format::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::RGBA8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
        case Format::BC1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case Format::BC1Srgb: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
        case Format::BC3: return VK_FORMAT_BC3_UNORM_BLOCK;
        case Format::BC3Srgb: return VK_FORMAT_BC3_SRGB_BLOCK;
        case Format::BC5: return VK_FORMAT_BC5_UNORM_BLOCK;
        case Format::BC7: return VK_FORMAT_BC7_UNORM_BLOCK;
        case Format::BC7Srgb: return VK_FORMAT_BC7_SRGB_BLOCK;
        case Format::R32Float: return VK_FORMAT_R32_SFLOAT;
        case Format::RGBA32Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case Format::BGRA8: return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::R8:    return VK_FORMAT_R8_UNORM;
        case Format::D32Float: return VK_FORMAT_D32_SFLOAT;
        case Format::RGBA16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
        }
        return VK_FORMAT_UNDEFINED;
    }

    constexpr auto DescriptorType(BindingType type) -> VkDescriptorType
    {
        switch (type)
        {
        case BindingType::ReadBuffer:
        case BindingType::WriteBuffer: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        case BindingType::SampledTexture: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        case BindingType::Sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
        case BindingType::StorageTexture: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        case BindingType::AccelerationStructure: return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        }
        return VK_DESCRIPTOR_TYPE_MAX_ENUM;
    }

    struct QueueState final
    {
        VkQueue handle{};
        VkSemaphore timeline{};
    };

    // Owned by one recorder until the public timeline releases it. Reset whole
    // pools together, never a descriptor set still referenced by an older draw.
    struct Arena final
    {
        VkDevice device{};
        VkCommandPool pool{};
        VkCommandBuffer commands{};
        VkQueryPool timestamps{};
        // Ordinary and update-after-bind pools, each with a separate ray variant.
        static constexpr std::size_t DescriptorClasses = 4;
        std::array<std::vector<VkDescriptorPool>, DescriptorClasses> descriptors;
        std::unique_ptr<Arena> next;

        ~Arena()
        {
            vkDestroyCommandPool(device, pool, nullptr);
            if (timestamps) vkDestroyQueryPool(device, timestamps, nullptr);
            for (auto& pools : descriptors)
                for (auto handle : pools)
                    vkDestroyDescriptorPool(device, handle, nullptr);
        }
    };

    struct Context final
    {
        decltype(DeviceDesc::diagnostic) diagnostic{};
        VkInstance instance{};
        VkDebugUtilsMessengerEXT messenger{};
        PFN_vkSetDebugUtilsObjectNameEXT setName{};
        PFN_vkCmdDrawMeshTasksEXT drawMesh{};
        PFN_vkCmdDrawMeshTasksIndirectCountEXT drawMeshIndirectCount{};
        PFN_vkCreateAccelerationStructureKHR createAcceleration{};
        PFN_vkDestroyAccelerationStructureKHR destroyAcceleration{};
        PFN_vkGetAccelerationStructureBuildSizesKHR accelerationSizes{};
        PFN_vkGetAccelerationStructureDeviceAddressKHR accelerationAddress{};
        PFN_vkCmdBuildAccelerationStructuresKHR buildAcceleration{};
        VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationLimits{};
        std::array<bool, 3> windows{};
        VkPhysicalDevice physical{};
        VkDevice device{};
        VkPhysicalDeviceProperties properties{};
        VkDeviceSize maxBufferSize{};
        VkPipelineCache cache{};
        std::shared_mutex cacheMutex;
        bool memoryBudget{};
        bool extendedDescriptors{};
        bool shaderDemote{};
        VkPhysicalDeviceVulkan12Properties descriptorLimits{};
        uint32_t family{};
        std::array<QueueState, 3> queues{};
        std::array<VkSampler, 2> samplers{};
        struct CustomSampler { Filter filter; Sampling options; VkSampler handle; };
        std::vector<CustomSampler> customSamplers;
        std::mutex samplerMutex;
        auto Sampler(Filter, const Sampling&) -> Result<VkSampler>;
        std::mutex arenaMutex;
        std::unique_ptr<Arena> freeArenas;
        std::size_t freeArenaCount{};
        MemoryPool pool;
        DeviceInfo info{};

        ~Context();

        template<class Handle>
        void Name(VkObjectType type, Handle handle, const std::string& label) const
        {
            if (!setName || label.empty())
                return;
            auto name = Structure<VkDebugUtilsObjectNameInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT);
            name.objectType = type;
            if constexpr (std::is_pointer_v<Handle>)
                name.objectHandle = reinterpret_cast<std::uintptr_t>(handle);
            else
                name.objectHandle = handle;
            name.pObjectName = label.c_str();
            setName(device, &name);
        }
    };

    auto AddSurfaceExtensions(Context& context, std::vector<const char*>& extensions) -> Result<void>;

    struct Buffer final : NativeResource
    {
        explicit Buffer(std::shared_ptr<Context> owner) : context(std::move(owner)) {}
        std::shared_ptr<Context> context;
        Allocation allocation;
        VkBuffer handle{};
        VkDeviceSize size{};

        ~Buffer() override
        {
            vkDestroyBuffer(context->device, handle, nullptr);
        }
    };

    struct Texture final : NativeResource
    {
        explicit Texture(std::shared_ptr<Context> owner) : context(std::move(owner)) {}
        std::shared_ptr<Context> context;
        Allocation allocation;
        std::shared_ptr<struct SwapchainData> swapchain;
        std::shared_ptr<Texture> storage;
        uint32_t mip{}, layer{};
        VkImage handle{};
        VkImageView view{}, mipChain{};
        VkExtent2D extent{};
        Format format{};

        ~Texture() override
        {
            if (swapchain)
                return;
            vkDestroyImageView(context->device, view, nullptr);
            vkDestroyImageView(context->device, mipChain, nullptr);
            if (!storage) vkDestroyImage(context->device, handle, nullptr);
        }
    };

    struct Pipeline final : NativeResource
    {
        explicit Pipeline(std::shared_ptr<Context> owner) : context(std::move(owner)) {}
        std::shared_ptr<Context> context;
        VkPipeline handle{};
        VkPipelineLayout layout{};
        VkDescriptorSetLayout descriptors{};
        VkPipelineBindPoint bindPoint{};
        bool extendedDescriptors{};
        bool accelerationDescriptors{};

        ~Pipeline() override
        {
            vkDestroyPipeline(context->device, handle, nullptr);
            vkDestroyPipelineLayout(context->device, layout, nullptr);
            vkDestroyDescriptorSetLayout(context->device, descriptors, nullptr);
        }
    };

    constexpr VkImageSubresourceRange ColorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    constexpr auto ImageRange(Format format) -> VkImageSubresourceRange
    {
        if (format == Format::D32Float)
            return {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        return ColorRange;
    }

    struct Use
    {
        VkPipelineStageFlags2 stages;
        VkAccessFlags2 access;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };

    constexpr auto Scope(Access access, bool image = false) -> Use
    {
        switch (access)
        {
        case Access::Undefined:
            return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
        case Access::CopySource:
            return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
        case Access::CopyDest:
            return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
        case Access::ComputeRead:
            return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, image ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        case Access::ComputeWrite:
            return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                    VK_IMAGE_LAYOUT_GENERAL};
        case Access::VertexRead:
            return {VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
        case Access::IndexRead:
            return {VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT};
        case Access::IndirectRead:
            return {VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT};
        case Access::ColorAttachment:
            return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        case Access::DepthRead:
            return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        case Access::DepthWrite:
            return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        case Access::FragmentRead:
            return {VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        case Access::Present:
            return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
        case Access::HostRead:
            return {VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
        }
        return {};
    }

    class VulkanBackend final : public Backend
    {
    public:
        auto Initialize(const DeviceDesc&) -> Result<void>;
        auto Budget() const -> MemoryBudget override;
        auto PipelineCache() -> Result<std::vector<std::byte>> override;
        auto Info() const -> const DeviceInfo& override { return m_context->info; }
        auto CreateSwapchain(const SwapchainDesc&) -> Result<std::unique_ptr<NativeSwapchain>> override;
        auto CreateBuffer(const BufferDesc&) -> Result<NativePtr> override;
        auto CreateTexture(const TextureDesc&) -> Result<NativePtr> override;
        auto CreateTextureSet(const TextureDesc&, uint32_t, uint32_t) -> Result<std::vector<NativePtr>> override;
        auto CreatePipeline(const PipelineDesc&) -> Result<NativePtr> override;
        auto Write(NativeResource&, uint64_t, std::span<const std::byte>) -> Result<void> override;
        auto Read(NativeResource&, uint64_t, std::span<std::byte>) -> Result<void> override;
        auto Record(uint32_t) -> Result<std::unique_ptr<Encoder>> override;
        auto Submit(uint32_t, std::span<Encoder* const>, std::span<const NativeWait>, uint64_t) -> Result<void> override;
        auto Completed(uint32_t) -> Result<uint64_t> override;
        auto Wait(uint32_t, uint64_t) -> Result<void> override;

    private:
        auto CreateCache(std::span<const std::byte>) -> Result<void>;
        std::shared_ptr<Context> m_context = std::make_shared<Context>();
    };
}
