#include <NGIN/Renderer/Woodland/DiagnosticFormat.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace
{
    namespace FS = std::filesystem;
    namespace D = NGIN::Renderer::Woodland::Diagnostics;
    static_assert(std::endian::native == std::endian::little);
    constexpr std::array Layers{"display", "linear", "depth", "objects", "motion", "clip"};

    struct Capture
    {
        FS::path root;
        std::string metadata;
        unsigned width{}, height{};

        explicit Capture(const FS::path& path) : root(FS::canonical(path))
        {
            const auto index = root / "capture.txt";
            if (!FS::is_regular_file(index) || FS::file_size(index) > 65536)
                throw std::runtime_error("Missing or invalid capture index in " + root.string());
            std::ifstream input(index, std::ios::binary);
            metadata.assign(std::istreambuf_iterator<char>(input), {});
            std::istringstream parser(metadata);
            std::string version;
            unsigned frames{}, poster{};
            if (!(parser >> version >> width >> height >> frames >> poster) || version != D::Version ||
                frames != D::Frames || poster != D::Poster || width < 320 || width > 8192 || height < 240 || height > 8192)
                throw std::runtime_error("Invalid capture header in " + root.string());
            for (auto shot : D::Shots)
                if (!metadata.contains(std::string("\n") + shot + " eye "))
                    throw std::runtime_error("Incomplete capture metadata in " + root.string());
        }
    };

    // Bind the profile to the exact reviewed bytes. This checksum is for
    // detecting accidental baseline changes, including in the clip sequence.
    struct Checksum
    {
        std::uint64_t value{14695981039346656037ull};

        void Add(const char* bytes, std::size_t count)
        {
            for (std::size_t i = 0; i < count; ++i)
                value = (value ^ static_cast<unsigned char>(bytes[i])) * 1099511628211ull;
        }
    };

    struct Error
    {
        double peak{}, sum{};
        std::uint64_t changed{}, samples{};

        void Add(double difference)
        {
            if (!std::isfinite(difference)) throw std::runtime_error("Non-finite diagnostic value");
            peak = std::max(peak, difference);
            sum += difference;
            changed += difference != 0;
            ++samples;
        }
    };

    enum class Data { RGB8, R32, RGB32, Id64 };

    template<class T>
    auto Read(const char* source) -> T
    {
        T result;
        std::memcpy(&result, source, sizeof(T));
        return result;
    }

    void Measure(const Capture& reference, const Capture& sample, const FS::path& file, Data type,
                 Checksum& checksum, Error& error)
    {
        const auto header = type == Data::Id64 ? std::string{} :
            D::Header(reference.width, reference.height, type == Data::RGB8 ? "P6" : type == Data::R32 ? "Pf" : "PF");
        const auto stride = type == Data::Id64 ? 8u : type == Data::RGB8 ? 1u : 4u;
        const auto channels = type == Data::Id64 || type == Data::R32 ? 1u : 3u;
        auto left = std::uint64_t(reference.width) * reference.height * channels * stride;
        const auto open = [&](const FS::path& path) {
            if (!FS::is_regular_file(path) || FS::file_size(path) != header.size() + left)
                throw std::runtime_error("Invalid diagnostic plane size in " + path.string());
            std::ifstream stream(path, std::ios::binary);
            stream.exceptions(std::ios::failbit | std::ios::badbit);
            std::string prefix(header.size(), ' ');
            stream.read(prefix.data(), std::streamsize(header.size()));
            if (prefix != header) throw std::runtime_error("Invalid plane header in " + path.string());
            return stream;
        };
        auto a = open(reference.root / file), b = open(sample.root / file);
        std::array<char, 65536> baseline, candidate;
        while (left)
        {
            const auto n = std::min<std::uint64_t>(left, baseline.size());
            a.read(baseline.data(), std::streamsize(n));
            b.read(candidate.data(), std::streamsize(n));
            checksum.Add(baseline.data(), n);
            for (std::size_t i = 0; i < n; i += stride)
            {
                if (type == Data::Id64)
                    error.Add(Read<std::uint64_t>(&baseline[i]) != Read<std::uint64_t>(&candidate[i]));
                else if (type == Data::RGB8)
                    error.Add(std::abs(static_cast<unsigned char>(baseline[i]) - static_cast<unsigned char>(candidate[i])));
                else
                    error.Add(std::abs(double(Read<float>(&baseline[i])) - Read<float>(&candidate[i])));
            }
            left -= n;
        }
    }

    struct Limits
    {
        double peak{}, mean{};
        std::uint64_t changed{};
    };

    struct Report
    {
        Checksum checksum;
        std::array<std::array<Limits, Layers.size()>, D::Shots.size()> shots{};
    };

    auto Compare(const Capture& reference, const Capture& sample) -> Report
    {
        if (reference.metadata != sample.metadata)
            throw std::runtime_error("Capture metadata differs. Match cameras, device, resolution and render path");
        Report report;
        report.checksum.Add(reference.metadata.data(), reference.metadata.size());
        for (std::size_t i = 0; i < D::Shots.size(); ++i)
        {
            const FS::path shot(D::Shots[i]);
            std::array<Error, Layers.size()> metrics{};
            const auto compare = [&](unsigned layer, const std::string& file, Data format) {
                Measure(reference, sample, shot / file, format, report.checksum, metrics[layer]);
            };
            for (unsigned frame = 0; frame < D::Frames; ++frame)
                compare(frame == D::Poster ? 0 : 5, D::ClipFrame(frame), Data::RGB8);
            compare(1, "linear.pfm", Data::RGB32);
            compare(2, "depth.pfm", Data::R32);
            compare(3, "objects.u64le", Data::Id64);
            compare(4, "motion.pfm", Data::RGB32);
            for (std::size_t k = 0; k < metrics.size(); ++k)
            {
                const auto& m = metrics[k];
                report.shots[i][k] = {m.peak, m.sum / double(m.samples), m.changed};
            }
        }
        return report;
    }

    void Calibrate(const FS::path& profile, const Capture& reference, int count, char** samples)
    {
        const auto output = FS::canonical(FS::absolute(profile).parent_path());
        const auto guard = [&](const FS::path& capture) {
            for (auto path = output; ; path = path.parent_path())
            {
                if (FS::equivalent(path, capture))
                    throw std::runtime_error("Write the profile outside capture directories");
                if (path == path.root_path()) break;
            }
        };
        guard(reference.root);
        Report limits;
        for (int repeat = 0; repeat < count; ++repeat)
        {
            const Capture other(samples[repeat]);
            guard(other.root);
            if (FS::equivalent(reference.root, other.root))
                throw std::runtime_error("Calibration requires an independent repeat capture");
            const auto observed = Compare(reference, other);
            if (repeat && limits.checksum.value != observed.checksum.value)
                throw std::runtime_error("Reference changed during calibration");
            limits.checksum = observed.checksum;
            for (std::size_t i = 0; i < D::Shots.size(); ++i)
                for (std::size_t k = 0; k < Layers.size(); ++k)
                {
                    auto& limit = limits.shots[i][k];
                    const auto& noise = observed.shots[i][k];
                    limit.peak = std::max(limit.peak, noise.peak);
                    limit.mean = std::max(limit.mean, noise.mean);
                    limit.changed = std::max(limit.changed, noise.changed);
                }
        }
        std::ofstream out(profile, std::ios::binary | std::ios::noreplace);
        if (!out) throw std::runtime_error("Choose a new, writable profile path");
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << D::Version << ' ' << limits.checksum.value << ' ' << count << '\n' << std::setprecision(17);
        for (std::size_t i = 0; i < D::Shots.size(); ++i)
            for (std::size_t k = 0; k < Layers.size(); ++k)
            {
                const auto& limit = limits.shots[i][k];
                out << D::Shots[i] << ' ' << Layers[k] << ' ' << limit.peak << ' ' << limit.mean << ' '
                    << limit.changed << '\n';
            }
        out.close();
        std::cout << "Wrote measured noise limits for " << count << " repeats. Review the images and limits manually.\n";
    }

    auto Check(const FS::path& profile, const Report& result) -> bool
    {
        std::ifstream in(profile);
        std::string version;
        std::uint64_t checksum{};
        unsigned repeats{};
        if (!(in >> version >> checksum >> repeats) || version != D::Version || !repeats)
            throw std::runtime_error("Invalid calibration profile");
        if (checksum != result.checksum.value)
            throw std::runtime_error("Reference changed since calibration. Explicit image review required");
        bool match = true;
        for (std::size_t i = 0; i < D::Shots.size(); ++i)
            for (std::size_t k = 0; k < Layers.size(); ++k)
            {
                std::string shot, layer;
                Limits limit;
                if (!(in >> shot >> layer >> limit.peak >> limit.mean >> limit.changed) ||
                    shot != D::Shots[i] || layer != Layers[k] || !std::isfinite(limit.peak) ||
                    !std::isfinite(limit.mean) || limit.mean < 0 || limit.peak < limit.mean)
                    throw std::runtime_error("Invalid shot or limits in profile");
                const auto& measured = result.shots[i][k];
                const bool pass = measured.peak <= limit.peak && measured.mean <= limit.mean &&
                                  measured.changed <= limit.changed;
                std::cout << (pass ? "PASS " : "FAIL ") << shot << ' ' << layer << " max " << measured.peak
                          << " / " << limit.peak << " mean " << measured.mean << " / " << limit.mean
                          << " changed " << measured.changed << " / " << limit.changed << '\n';
                match &= pass;
            }
        if (in >> version) throw std::runtime_error("Unexpected calibration records");
        return match;
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc >= 5 && std::string_view(argv[1]) == "calibrate")
        {
            Calibrate(argv[2], Capture(argv[3]), argc - 4, argv + 4);
            return 0;
        }
        if (argc == 5 && std::string_view(argv[1]) == "check")
            return Check(argv[2], Compare(Capture(argv[3]), Capture(argv[4]))) ? 0 : 1;
        throw std::runtime_error("Usage: ForestCompare calibrate PROFILE REFERENCE REPEAT... | check PROFILE REFERENCE CANDIDATE");
    }
    catch (const std::exception& e)
    {
        std::cerr << "ForestCompare: " << e.what() << '\n';
        return 2;
    }
}
