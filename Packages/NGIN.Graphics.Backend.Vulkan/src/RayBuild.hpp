#pragma once

#include "VulkanInternal.hpp"

namespace NGIN::Graphics::Vulkan::Detail
{
    struct RayScene final : NativeResource
    {
        explicit RayScene(const std::shared_ptr<Context>& context) : bottomStorage(context), topStorage(context) {}
        Buffer bottomStorage, topStorage;
        VkAccelerationStructureKHR bottom{}, top{};

        ~RayScene() override
        {
            const auto& context = topStorage.context;
            if (top) context->destroyAcceleration(context->device, top, nullptr);
            if (bottom) context->destroyAcceleration(context->device, bottom, nullptr);
        }
    };

    // Kept by the build recording through its timeline point. Only the two
    // result buffers and acceleration structures survive into later frames.
    struct RayBuild
    {
        explicit RayBuild(const std::shared_ptr<Context>& context) : input(context), scratch(context) {}
        Buffer input, scratch;

        static auto Allocate(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool upload = false)
            -> Result<VkDeviceAddress>
        {
            auto& context = *buffer.context;
            if (!size || size > context.maxBufferSize)
                return Failure("Ray buffer size", VK_ERROR_FEATURE_NOT_PRESENT);
            auto create = Structure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
            create.size = buffer.size = size;
            create.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
            if (const auto status = CreateHandle(buffer.handle, vkCreateBuffer, context.device, &create, nullptr);
                status != VK_SUCCESS)
                return Failure("vkCreateBuffer for ray query", status);
            const auto memory = upload ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            const VkMemoryPropertyFlags preferred = upload ? VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : 0u;
            if (const auto status = context.pool.Bind(buffer.allocation, buffer.handle, VK_NULL_HANDLE, memory, preferred, true);
                status != VK_SUCCESS)
                return Failure("Ray buffer memory allocation", status);
            auto info = Structure<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
            info.buffer = buffer.handle;
            const auto address = vkGetBufferDeviceAddress(context.device, &info);
            if (!address) return Failure("vkGetBufferDeviceAddress", VK_ERROR_UNKNOWN);
            return address;
        }

        auto Record(VkCommandBuffer cmd, std::span<const std::array<float, 3>> vertices, bool allowUpdate,
                    const RayScene* source) -> Result<NativePtr>
        {
            auto& context = *input.context;
            const auto count = static_cast<uint32_t>(vertices.size() / 3);
            if (count > context.accelerationLimits.maxPrimitiveCount)
                return Failure("Triangle count exceeds Vulkan limit", VK_ERROR_FEATURE_NOT_PRESENT);
            VkAccelerationStructureInstanceKHR instance{};
            instance.transform.matrix[0][0] = instance.transform.matrix[1][1] = instance.transform.matrix[2][2] = 1;
            instance.mask = 0xff;
            const auto address = Allocate(input, sizeof(instance) + vertices.size_bytes(),
                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true);
            if (!address) return std::unexpected(address.error());

            auto geometry = Structure<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
            geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& triangles = geometry.geometry.triangles;
            triangles = Structure<VkAccelerationStructureGeometryTrianglesDataKHR>(
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR);
            triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles.vertexData.deviceAddress = *address + sizeof(instance);
            triangles.vertexStride = sizeof(vertices.front());
            triangles.maxVertex = static_cast<uint32_t>(vertices.size() - 1);
            triangles.indexType = VK_INDEX_TYPE_NONE_KHR;

            auto instances = Structure<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
            instances.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
            instances.geometry.instances = Structure<VkAccelerationStructureGeometryInstancesDataKHR>(
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR);
            instances.geometry.instances.data.deviceAddress = *address;

            VkDeviceSize scratchSize{};
            auto prepare = [&](VkAccelerationStructureBuildGeometryInfoKHR& build, Buffer& storage,
                               VkAccelerationStructureKHR& output, uint32_t primitives) -> Result<void>
            {
                build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
                if (allowUpdate) build.flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
                build.mode = source ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR :
                                      VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
                if (source)
                    build.srcAccelerationStructure = build.type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR ?
                        source->top : source->bottom;
                build.geometryCount = 1;
                auto sizes = Structure<VkAccelerationStructureBuildSizesInfoKHR>(
                    VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
                context.accelerationSizes(context.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                          &build, &primitives, &sizes);
                scratchSize = std::max(scratchSize, source ? sizes.updateScratchSize : sizes.buildScratchSize);
                auto data = Allocate(storage, sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
                if (!data) return std::unexpected(data.error());
                auto create = Structure<VkAccelerationStructureCreateInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR);
                create.buffer = storage.handle;
                create.size = storage.size;
                create.type = build.type;
                if (const auto status = CreateHandle(output, context.createAcceleration, context.device, &create, nullptr);
                    status != VK_SUCCESS)
                    return Failure("vkCreateAccelerationStructureKHR", status);
                build.dstAccelerationStructure = output;
                return {};
            };
            auto scene = std::make_unique<RayScene>(input.context);
            auto bottom = Structure<VkAccelerationStructureBuildGeometryInfoKHR>(
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
            auto top = bottom;
            bottom.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            bottom.pGeometries = &geometry;
            top.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
            top.pGeometries = &instances;
            if (auto result = prepare(bottom, scene->bottomStorage, scene->bottom, count); !result)
                return std::unexpected(result.error());
            if (auto result = prepare(top, scene->topStorage, scene->top, 1); !result)
                return std::unexpected(result.error());
            auto info = Structure<VkAccelerationStructureDeviceAddressInfoKHR>(
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR);
            info.accelerationStructure = scene->bottom;
            instance.accelerationStructureReference = context.accelerationAddress(context.device, &info);
            if (!instance.accelerationStructureReference)
                return Failure("vkGetAccelerationStructureDeviceAddressKHR", VK_ERROR_UNKNOWN);
            std::memcpy(input.allocation.Data(), &instance, sizeof(instance));
            std::memcpy(input.allocation.Data() + sizeof(instance), vertices.data(), vertices.size_bytes());
            if (auto status = input.allocation.Synchronize(true); status != VK_SUCCESS)
                return Failure("Flush ray query input", status);

            const VkDeviceSize mask = context.accelerationLimits.minAccelerationStructureScratchOffsetAlignment - 1;
            auto work = Allocate(scratch, scratchSize + mask, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            if (!work) return std::unexpected(work.error());
            bottom.scratchData.deviceAddress = top.scratchData.deviceAddress = (*work + mask) & ~mask;
            VkAccelerationStructureBuildRangeInfoKHR range{};
            const auto* ranges = &range;
            range.primitiveCount = count;
            context.buildAcceleration(cmd, 1, &bottom, &ranges);

            auto barrier = Structure<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
            barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
            barrier.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            barrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            auto dependency = Structure<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(cmd, &dependency);
            range.primitiveCount = 1;
            context.buildAcceleration(cmd, 1, &top, &ranges);
            barrier.dstStageMask |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
            vkCmdPipelineBarrier2(cmd, &dependency);
            return scene;
        }
    };
}
