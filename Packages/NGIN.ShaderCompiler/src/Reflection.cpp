#include "Reflection.hpp"

#include <charconv>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace NGIN::ShaderCompiler
{
    namespace
    {
        auto Number(std::string_view text) -> std::uint32_t
        {
            std::uint32_t result{};
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result);
            if (error != std::errc{} || end != text.data() + text.size())
                throw std::runtime_error("invalid DXC register number '" + std::string(text) + "'");
            return result;
        }

        // Read DXC's compiled resource table. HLSL register numbers are local to
        // their register class. A Vulkan binding can intentionally have a different index.
        auto ReflectDxil(std::string_view listing) -> Resources
        {
            const auto start = listing.find("; Resource Bindings:");
            const auto header = listing.find("; -----", start);
            if (header == listing.npos)
                throw std::runtime_error("missing DXIL resource reflection");
            std::istringstream definitions{std::string(listing.substr(0, start))};
            std::map<std::string, std::uint32_t> strides;
            std::string line, buffer;
            constexpr std::string_view prefix = "; Resource bind info for ";
            while (std::getline(definitions, line))
            {
                if (line.starts_with(prefix))
                    std::istringstream(line.substr(prefix.size())) >> buffer;
                if (!buffer.empty() && line.contains("$Element;") && line.contains("Size:"))
                {
                    if (!(std::istringstream(line.substr(line.find("Size:") + 5)) >> strides[buffer]))
                        throw std::runtime_error("invalid DXIL stride for " + buffer);
                    buffer.clear();
                }
            }
            std::istringstream lines{std::string(listing.substr(header))};
            std::getline(lines, line);
            Resources resources;
            // DXC's resource table prints "f32" for both scalar and vector UAVs.
            // Use the corresponding typed metadata entry to recover vector width.
            std::map<std::uint32_t, std::uint32_t> storageFloats;
            if (listing.contains("RWTexture2D<"))
            {
                std::istringstream metadata{std::string(listing.substr(header))};
                while (std::getline(metadata, line))
                {
                    if (!line.starts_with('!') || !line.contains("RWTexture2D<")) continue;
                    const auto begin = line.find("!{i32 ");
                    if (begin == line.npos) continue;
                    const auto first = begin + 6;
                    const auto id = Number(std::string_view(line).substr(first, line.find(',', first) - first));
                    if (line.contains("RWTexture2D<float>")) storageFloats[id] = 1;
                    if (line.contains("RWTexture2D<vector<float, 4>")) storageFloats[id] = 4;
                }
            }
            while (std::getline(lines, line))
            {
                std::istringstream fields(line);
                std::string marker, name, type, format, dim, id, reg, count;
                if (!(fields >> marker >> name))
                    break;
                if (marker != ";" || !(fields >> type >> format >> dim >> id >> reg >> count))
                    throw std::runtime_error("unrecognized DXIL resource row " + line);

                BindingKind kind;
                if (reg.starts_with("cb")) kind = BindingKind::ConstantBuffer;
                else if (reg.starts_with('t')) kind = dim == "ras" ? BindingKind::AccelerationStructure : BindingKind::ShaderResource;
                else if (reg.starts_with('u')) kind = BindingKind::UnorderedAccess;
                else if (reg.starts_with('s')) kind = BindingKind::Sampler;
                else throw std::runtime_error("unknown DXIL register " + reg);

                std::string_view digits{reg};
                digits.remove_prefix(kind == BindingKind::ConstantBuffer ? 2 : 1);
                const auto comma = digits.find(",space");
                const auto slot = Number(digits.substr(0, comma));
                const auto space = comma == digits.npos ? 0u : Number(digits.substr(comma + 6));
                const auto length = count == "unbounded" ? 0u : Number(count);
                const auto stride = format == "struct" ? strides.at(name) : 0u;
                const auto floats = kind == BindingKind::UnorderedAccess && dim == "2d" && id.starts_with('U')
                    ? storageFloats[Number(std::string_view(id).substr(1))] : 0u;
                if (!resources.emplace(name, Resource{kind, slot, space, length, stride, dim == "2d", floats}).second)
                    throw std::runtime_error("duplicate DXIL resource " + name);
            }
            return resources;
        }

        // DXC emits canonical SPIR-V disassembly with -Fc. Follow the variable
        // through its pointer and element type instead of inferring it from its name.
        auto ReflectSpirV(std::string_view listing) -> Resources
        {
            if (listing.find("OpEntryPoint ") == listing.npos)
                throw std::runtime_error("missing SPIR-V entry point");
            std::istringstream lines{std::string(listing)};
            std::map<std::string, std::string> names, pointers, elements, storage;
            std::map<std::string, std::uint32_t> sets, slots, strides;
            std::map<std::string, std::uint32_t> storageFloats;
            std::map<std::string, std::string> firstMembers, constants, lengths;
            std::set<std::string> readOnly, samplers, storageImages, textures, acceleration;
            std::string line;
            while (std::getline(lines, line))
            {
                std::istringstream tokens(line);
                std::string id, op, field, value;
                if (!(tokens >> id) || id == ";") continue;
                if (id == "OpName")
                {
                    if (tokens >> id >> std::quoted(value)) names[id] = value;
                }
                else if (id == "OpDecorate" || id == "OpMemberDecorate")
                {
                    const bool member = id == "OpMemberDecorate";
                    tokens >> id;
                    if (member) tokens >> field;
                    tokens >> field >> value;
                    if (field == "DescriptorSet") sets[id] = Number(value);
                    if (field == "Binding") slots[id] = Number(value);
                    if (field == "ArrayStride") strides[id] = Number(value);
                    if (field == "NonWritable") readOnly.insert(id);
                }
                else if (tokens >> field >> op && field == "=")
                {
                    if (op == "OpTypeSampler") samplers.insert(id);
                    if (op == "OpTypeAccelerationStructureKHR") acceleration.insert(id);
                    tokens >> value;
                    if (op == "OpVariable")
                    {
                        pointers[id] = value;
                        tokens >> storage[id];
                    }
                    else if (op == "OpTypePointer") tokens >> elements[id];
                    else if (op == "OpTypeStruct") firstMembers[id] = value;
                    else if (op == "OpConstant") tokens >> constants[id];
                    else if (op == "OpTypeArray" || op == "OpTypeRuntimeArray")
                    {
                        elements[id] = value;
                        if (op == "OpTypeArray") tokens >> lengths[id];
                        else lengths[id] = {};
                    }
                    else if (op == "OpTypeImage")
                    {
                        std::string dim, depth, arrayed, ms, sampled;
                        tokens >> dim >> depth >> arrayed >> ms >> sampled;
                        if (sampled == "2")
                        {
                            storageImages.insert(id);
                            std::string format;
                            tokens >> format;
                            if (format == "R32f") storageFloats[id] = 1;
                            if (format == "Rgba32f") storageFloats[id] = 4;
                        }
                        if (dim == "2D" && arrayed == "0" && ms == "0") textures.insert(id);
                    }
                }
            }

            Resources resources;
            for (const auto& [id, slot] : slots)
            {
                if (!names.contains(id) || !sets.contains(id) || !pointers.contains(id))
                    throw std::runtime_error("incomplete SPIR-V resource " + id);
                auto type = pointers.at(id);
                std::uint32_t count = 1;
                while (elements.contains(type))
                {
                    if (lengths.contains(type))
                    {
                        const auto& length = lengths.at(type);
                        const auto dimension = length.empty() ? 0u : Number(constants.at(length));
                        if (dimension && count > std::numeric_limits<std::uint32_t>::max() / dimension)
                            throw std::runtime_error("descriptor count exceeds 32 bits for " + names.at(id));
                        count *= dimension;
                    }
                    type = elements.at(type);
                }

                auto kind = BindingKind::ShaderResource;
                if (storage.at(id) == "Uniform") kind = BindingKind::ConstantBuffer;
                else if (acceleration.contains(type)) kind = BindingKind::AccelerationStructure;
                else if (samplers.contains(type)) kind = BindingKind::Sampler;
                else if (storageImages.contains(type) ||
                         (storage.at(id) == "StorageBuffer" && !readOnly.contains(type) && !readOnly.contains(id)))
                    kind = BindingKind::UnorderedAccess;
                const auto stride = storage.at(id) == "StorageBuffer" && firstMembers.contains(type) &&
                                    !names[type].contains("ByteAddressBuffer")
                                        ? strides.at(firstMembers.at(type)) : 0u;
                if (!resources.emplace(names.at(id), Resource{kind, slot, sets.at(id), count, stride, textures.contains(type),
                                                              storageFloats[type]}).second)
                    throw std::runtime_error("duplicate SPIR-V resource " + names.at(id));
            }
            return resources;
        }
    }

    auto ColorOutputs(std::string_view listing, Format format) -> std::uint32_t
    {
        std::uint32_t mask = 0;
        const auto add = [&](std::uint32_t slot) {
            if (slot >= 8) throw std::runtime_error("fragment output exceeds attachment limit");
            mask |= 1u << slot;
        };
        std::string line;
        if (format == Format::Dxil)
        {
            const auto signature = listing.find("; Output signature:");
            if (signature == listing.npos) throw std::runtime_error("missing DXIL output signature");
            std::istringstream lines{std::string(listing.substr(signature))};
            while (std::getline(lines, line))
            {
                if (!line.starts_with(';')) break;
                std::string marker, semantic, index, components, slot, system;
                if (std::istringstream(line) >> marker >> semantic >> index >> components >> slot >> system &&
                    system == "TARGET")
                    add(Number(slot));
            }
        }
        else
        {
            std::map<std::string, std::uint32_t> locations;
            std::set<std::string> outputs;
            std::istringstream lines{std::string(listing)};
            while (std::getline(lines, line))
            {
                std::istringstream tokens(line);
                std::string id, field, op, value, storage;
                if (!(tokens >> id >> field >> op >> value)) continue;
                if (id == "OpDecorate" && op == "Location") locations[field] = Number(value);
                if (op == "OpVariable" && tokens >> storage && storage == "Output") outputs.insert(id);
            }
            for (const auto& id : outputs)
                if (locations.contains(id)) add(locations.at(id));
        }
        return mask;
    }

    auto Reflect(std::string_view listing, Format format) -> Resources
    {
        auto resources = format == Format::SpirV ? ReflectSpirV(listing) : ReflectDxil(listing);
        std::set<std::tuple<std::uint32_t, std::uint32_t, BindingKind>> used;
        for (const auto& [name, resource] : resources)
        {
            const auto group = format == Format::SpirV || resource.kind == BindingKind::AccelerationStructure
                ? BindingKind::ShaderResource : resource.kind;
            if (!used.emplace(resource.space, resource.slot, group).second)
                throw std::runtime_error("conflicting descriptor slot for " + name);
        }
        return resources;
    }

    auto VerifyCompatibility(const Resources& spirv, const Resources& dxil) -> void
    {
        if (spirv.size() != dxil.size())
            throw std::runtime_error("different numbers of resources in SPIR-V and DXIL");
        for (const auto& [name, resource] : spirv)
            if (!dxil.contains(name) || dxil.at(name).kind != resource.kind ||
                dxil.at(name).count != resource.count || dxil.at(name).stride != resource.stride ||
                dxil.at(name).texture2D != resource.texture2D || dxil.at(name).storageFloats != resource.storageFloats)
                throw std::runtime_error("resource name, kind, count, stride or image type differs in SPIR-V and DXIL for " + name);
    }
}
