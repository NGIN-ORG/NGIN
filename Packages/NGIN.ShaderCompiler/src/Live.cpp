#include <NGIN/ShaderCompiler/Live.hpp>
#include "Compiler.hpp"

#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace NGIN::ShaderCompiler
{
    namespace
    {
        namespace fs = std::filesystem;
        using Files = std::map<fs::path, fs::file_time_type>;

        auto Modified(const fs::path& path) -> fs::file_time_type
        {
            std::error_code error;
            return fs::last_write_time(path, error);
        }

        auto Changed(const Files& files) -> bool
        {
            for (const auto& [path, stamp] : files)
                if (Modified(path) != stamp) return true;
            return false;
        }

        // Own the strings, reflection and aligned bytecode behind a Shader
        // view. Consumers can keep a revision past the watcher's lifetime.
        struct Storage
        {
            std::string name;
            Resources resources;
            std::vector<std::uint32_t> words;
            std::vector<Binding> bindings;
            Shader view;

            explicit Storage(Driver::Variant variant)
                : name(std::move(variant.name)), resources(std::move(variant.bindings)),
                  words((variant.code.size() + 3) / 4)
            {
                std::memcpy(words.data(), variant.code.data(), variant.code.size());
                for (const auto& [key, r] : resources)
                    bindings.push_back({key, r.kind, r.slot, r.space, r.count, r.stride, r.texture2D, r.storageFloats});
                view = {name, variant.format, std::as_bytes(std::span(words)).first(variant.code.size()),
                        bindings, variant.fingerprint, variant.colorOutputs};
            }
        };
    }

    struct Live::State
    {
        fs::path source;
        Format format;
        std::mutex mutex;
        std::condition_variable wake;
        bool stopping{};
        std::uint64_t requested{1};
        std::optional<Revision> ready;
        std::thread worker;

        State(fs::path path, Format target)
            : source(std::move(path)), format(target), worker([this] { Watch(); }) {}

        ~State()
        {
            {
                const std::lock_guard lock(mutex);
                stopping = true;
            }
            wake.notify_one();
            worker.join();
        }

        void Watch()
        {
            Files files{{source, Modified(source)}};
            std::uint64_t seen{};
            for (;;)
            {
                {
                    std::unique_lock lock(mutex);
                    wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return stopping || requested != seen; });
                    if (stopping) return;
                    if (requested == seen)
                    {
                        lock.unlock();
                        if (!Changed(files)) continue;
                        lock.lock();
                        if (stopping) return;
                        ++requested;
                        ready.reset();
                    }
                    seen = requested;
                }

                for (auto& [file, stamp] : files) stamp = Modified(file);
                Revision revision{seen};
                try
                {
                    const Driver::Scratch scratch(fs::temp_directory_path() / "shader");
                    std::set<fs::path> dependencies{source};
                    const auto compiler = Driver::MakeCompiler(format);
                    auto storage = std::make_shared<Storage>(Driver::Compile(compiler, source, scratch, dependencies));
                    revision.shader = std::shared_ptr<const Shader>(storage, &storage->view);
                    Files next;
                    for (const auto& file : dependencies)
                        next.emplace(file, files.contains(file) ? files.at(file) : Modified(file));
                    files = std::move(next);
                }
                catch (const std::exception& e)
                {
                    revision.diagnostic = e.what();
                }

                // Edits can land while DXC reads the source or its includes.
                if (Changed(files)) continue;
                const std::lock_guard lock(mutex);
                if (requested == seen) ready = std::move(revision);
            }
        }
    };

    Live::Live(std::filesystem::path source, Format format)
    {
        if (!source.is_absolute() || source.extension() != ".hlsl")
            throw std::invalid_argument("Live shader requires an absolute .hlsl source path");
        m_state = std::make_unique<State>(std::move(source), format);
    }

    Live::~Live() = default;

    void Live::Reload()
    {
        {
            const std::lock_guard lock(m_state->mutex);
            ++m_state->requested;
            m_state->ready.reset();
        }
        m_state->wake.notify_one();
    }

    auto Live::Poll() -> std::optional<Revision>
    {
        const std::lock_guard lock(m_state->mutex);
        return std::exchange(m_state->ready, std::nullopt);
    }
}
