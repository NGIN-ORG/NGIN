#pragma once

#include <filesystem>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace NGIN::CLI
{
    // A persistent inode lets competing processes lock the same object. The OS
    // releases ownership on exit, including after an interrupted directory swap.
    class ExclusiveFileLock
    {
    public:
        explicit ExclusiveFileLock(const std::filesystem::path &path)
        {
#ifdef _WIN32
            m_handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (m_handle != INVALID_HANDLE_VALUE) return;
#else
            m_fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
            if (m_fd >= 0)
            {
                if (flock(m_fd, LOCK_EX | LOCK_NB) == 0) return;
                close(m_fd);
            }
#endif
            throw std::runtime_error("cannot acquire exclusive writer lock: " + path.string());
        }

        ExclusiveFileLock(const ExclusiveFileLock &) = delete;
        auto operator=(const ExclusiveFileLock &) -> ExclusiveFileLock & = delete;

        ~ExclusiveFileLock()
        {
#ifdef _WIN32
            CloseHandle(m_handle);
#else
            close(m_fd);
#endif
        }

    private:
#ifdef _WIN32
        HANDLE m_handle{INVALID_HANDLE_VALUE};
#else
        int m_fd{-1};
#endif
    };
}
