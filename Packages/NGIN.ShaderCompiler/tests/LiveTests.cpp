#include <NGIN/ShaderCompiler/Live.hpp>

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
    namespace fs = std::filesystem;
    using namespace NGIN::ShaderCompiler;
    using namespace std::chrono_literals;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Wait(Live& live) -> Revision
    {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (auto result = live.Poll()) return std::move(*result);
            std::this_thread::sleep_for(10ms);
        }
        throw std::runtime_error("Shader compilation timed out");
    }

    void Test(Format format)
    {
        const auto directory = fs::absolute("live shaders");
        fs::create_directories(directory);
        const auto source = directory / "Example.ps.hlsl";
        const auto include = directory / "Constant.hlsli";
        std::ofstream(source) << R"(#include "Constant.hlsli"
Texture2D<float4> image : register(t2);
SamplerState state : register(s3);
float4 main(float2 uv : TEXCOORD0) : SV_Target0 { return image.Sample(state, uv) * Scale; }
)";
        std::ofstream(include) << "static const float Scale = .4;\n";

        std::shared_ptr<const Shader> original;
        {
            Live live(source, format);
            auto first = Wait(live);
            Check(first.shader != nullptr, first.diagnostic.c_str());
            original = first.shader;
            Check(original->format == format && original->colorOutputs == 1 && original->bindings.size() == 2,
                  "Wrong shader reflection");
            Check(!live.Poll(), "Repeated revision");

            std::ofstream(include) << "#error broken revision\n";
            auto bad = Wait(live);
            Check(bad.number > first.number && !bad.shader && bad.diagnostic.contains("broken revision"),
                  "Missing include diagnostic");
            std::ofstream(include) << "static const float Scale = .9;\n";
            auto recovered = Wait(live);
            Check(recovered.number > bad.number && recovered.shader &&
                  recovered.shader->buildFingerprint != original->buildFingerprint, "Lost include edit");
            for (int i = 0; i < 10; ++i) live.Reload();
            auto latest = Wait(live);
            Check(latest.number == recovered.number + 10 && latest.shader &&
                  latest.shader->buildFingerprint == recovered.shader->buildFingerprint,
                  "Forced builds did not coalesce to the latest revision");
        }
        Check(original->name == "Example.ps" && original->bindings[0].name == "image" &&
              !original->bytecode.empty(), "Revision storage expired");
    }
}

int main()
try
{
    Test(Format::SpirV);
#ifdef _WIN32
    Test(Format::Dxil);
#endif
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
