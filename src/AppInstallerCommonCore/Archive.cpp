// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "Public/winget/Archive.h"
#include "Public/AppInstallerProgress.h"
#include <AppInstallerLogging.h>
#include <AppInstallerStrings.h>
#include <charconv>
#include <cstddef>

// TODO: Move include statement to pch.h and resolve build errors
#pragma warning( push )
#pragma warning ( disable : 4189 4244 26451 )
#include <pure.h>
#pragma warning ( pop )

namespace AppInstaller::Archive
{
    using unique_pidlist_absolute = wil::unique_any<PIDLIST_ABSOLUTE, decltype(&::CoTaskMemFree), ::CoTaskMemFree>;
    using unique_lpitemidlist = wil::unique_any<LPITEMIDLIST, decltype(&::CoTaskMemFree), ::CoTaskMemFree>;

    HRESULT TryExtractArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destPath)
    {
        wil::com_ptr<IFileOperation> pFileOperation;
        RETURN_IF_FAILED(CoCreateInstance(CLSID_FileOperation, NULL, CLSCTX_ALL, IID_PPV_ARGS(&pFileOperation)));
        RETURN_IF_FAILED(pFileOperation->SetOperationFlags(FOF_NO_UI));

        wil::com_ptr<IShellItem> pShellItemTo;
        RETURN_IF_FAILED(SHCreateItemFromParsingName(destPath.c_str(), NULL, IID_PPV_ARGS(&pShellItemTo)));

        unique_pidlist_absolute pidlFull;
        RETURN_IF_FAILED(SHParseDisplayName(archivePath.c_str(), NULL, &pidlFull, 0, NULL));

        wil::com_ptr<IShellFolder> pArchiveShellFolder;
        RETURN_IF_FAILED(SHBindToObject(NULL, pidlFull.get(), NULL, IID_PPV_ARGS(&pArchiveShellFolder)));

        wil::com_ptr<IEnumIDList> pEnumIdList;
        RETURN_IF_FAILED(pArchiveShellFolder->EnumObjects(nullptr, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, &pEnumIdList));

        unique_lpitemidlist pidlChild;
        ULONG nFetched;
        while (pEnumIdList->Next(1, wil::out_param_ptr<LPITEMIDLIST*>(pidlChild), &nFetched) == S_OK && nFetched == 1)
        {
            wil::com_ptr<IShellItem> pShellItemFrom;
            STRRET strFolderName;
            WCHAR szFolderName[MAX_PATH];
            RETURN_IF_FAILED(pArchiveShellFolder->GetDisplayNameOf(pidlChild.get(), SHGDN_INFOLDER | SHGDN_FORPARSING, &strFolderName));
            RETURN_IF_FAILED(StrRetToBuf(&strFolderName, pidlChild.get(), szFolderName, MAX_PATH));
            RETURN_IF_FAILED(SHCreateItemWithParent(pidlFull.get(), pArchiveShellFolder.get(), pidlChild.get(), IID_PPV_ARGS(&pShellItemFrom)));
            RETURN_IF_FAILED(pFileOperation->CopyItem(pShellItemFrom.get(), pShellItemTo.get(), NULL, NULL));
        }

        RETURN_IF_FAILED(pFileOperation->PerformOperations());
        return S_OK;
    }

    namespace
    {
        using namespace std::string_view_literals;

        // bsdtar escapes control characters and literal backslashes in its listing. Reject
        // escapes rather than guessing how an installed version encodes a Windows path.
        bool IsSafeTarPath(std::string_view path, bool directory)
        {
            if (path.empty() || path.size() > PURE_PATH_MAX || path.front() == '/' ||
                path.find_first_of("\\:*?\"<>|") != path.npos ||
                path.find(" link to ") != path.npos || path.find(" -> ") != path.npos ||
                std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 0x20 || c > 0x7e; }))
            {
                return false;
            }

            // A directory entry for the archive root is common when archiving `.`.
            if (directory && (path == "." || path == "./"))
            {
                return true;
            }
            while (path.substr(0, 2) == "./")
            {
                path.remove_prefix(2);
            }
            if (directory && !path.empty() && path.back() == '/')
            {
                path.remove_suffix(1);
            }

            for (;;)
            {
                const auto slash = path.find('/');
                const auto part = path.substr(0, slash);
                if (part.empty() || part.size() > PURE_PATH_COMPONENT_MAX || part.front() == ' ' ||
                    part.back() == ' ' || part.back() == '.')
                {
                    return false;
                }

                // Device names are reserved even when followed by an extension.
                auto stem = part.substr(0, part.find('.'));
                while (!stem.empty() && stem.back() == ' ')
                {
                    stem.remove_suffix(1);
                }
                const auto lower = Utility::ToLower(stem);
                if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul" ||
                    lower == "conin$" || lower == "conout$" || lower == "clock$" ||
                    (lower.size() == 4 && (lower.compare(0, 3, "com") == 0 || lower.compare(0, 3, "lpt") == 0) &&
                        lower.back() >= '0' && lower.back() <= '9'))
                {
                    return false;
                }
                if (slash == path.npos)
                {
                    return true;
                }
                path.remove_prefix(slash + 1);
            }
        }

        bool HasUnsupportedCompression(std::string_view bytes)
        {
            // Recognize these before invoking tar.exe: older bundled versions may report
            // only a filter initialization failure (or try to launch an external decoder).
            return bytes.substr(0, 3) == "BZh"sv || bytes.substr(0, 6) == "\xfd" "7zXZ\0"sv ||
                bytes.substr(0, 4) == "\x28\xb5\x2f\xfd"sv || bytes.substr(0, 4) == "\x04\x22\x4d\x18"sv ||
                (bytes.size() >= 4 && (static_cast<unsigned char>(bytes[0]) & 0xf0) == 0x50 &&
                    bytes.substr(1, 3) == "\x2a\x4d\x18"sv);
        }

        bool HasTarHeader(std::string_view bytes)
        {
            // Check a single tar header before letting tar.exe bid on formats or filters.
            // In particular, gzip must contain tar directly, not another compression layer.
            constexpr size_t headerSize = 512;
            constexpr size_t checksumOffset = 148;
            constexpr size_t checksumLength = 8;
            if (bytes.size() != headerSize || bytes.front() == '\0')
            {
                return false;
            }
            auto field = bytes.substr(checksumOffset, checksumLength);
            const auto start = field.find_first_not_of(' ');
            if (start == field.npos)
            {
                return false;
            }
            field.remove_prefix(start);
            unsigned int expected = 0;
            const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), expected, 8);
            if (error != std::errc{} || !std::all_of(end, field.data() + field.size(), [](char c) { return c == ' ' || c == '\0'; }))
            {
                return false;
            }
            unsigned int actual = 0;
            for (size_t i = 0; i < bytes.size(); ++i)
            {
                actual += (i >= checksumOffset && i < checksumOffset + checksumLength) ? ' ' : static_cast<unsigned char>(bytes[i]);
            }
            return actual == expected;
        }

        HRESULT CheckTarHeader(const std::filesystem::path& source, std::string_view& compression)
        {
            char header[512];
            std::ifstream stream{ source, std::ios::binary };
            stream.read(header, sizeof(header));
            std::string_view bytes{ header, static_cast<size_t>(stream.gcount()) };
            compression = "none"sv;
            if (bytes.substr(0, 2) == "\x1f\x8b"sv)
            {
                gzFile gzip = gzopen_w(source.c_str(), "rb");
                RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_DATA), !gzip);
                const auto closeGzip = wil::scope_exit([&] { gzclose(gzip); });
                const int read = gzread(gzip, header, sizeof(header));
                RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_DATA), read < 0);
                bytes = { header, static_cast<size_t>(read) };
                compression = "gzip"sv;
            }
            if (!HasTarHeader(bytes))
            {
                RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_UNSUPPORTED_COMPRESSION),
                    HasUnsupportedCompression(bytes) || (compression == "gzip" && bytes.substr(0, 2) == "\x1f\x8b"sv));
                return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
            }
            return S_OK;
        }

        class TarListing
        {
        public:
            explicit TarListing(std::string_view compression) : m_compression(compression) {}

            bool Read(std::string_view output)
            {
                while (!output.empty())
                {
                    const auto newline = output.find('\n');
                    const auto fragment = output.substr(0, newline);
                    if (m_line.size() + fragment.size() > PURE_PATH_MAX + 256)
                    {
                        return false;
                    }
                    m_line.append(fragment);
                    if (newline == output.npos)
                    {
                        return true;
                    }
                    if (!ReadLine(m_line))
                    {
                        return false;
                    }
                    m_line.clear();
                    output.remove_prefix(newline + 1);
                }
                return true;
            }

            bool Complete() const { return m_line.empty() && m_hasTarFormat && m_entryCount != 0; }

        private:
            bool ReadLine(std::string_view line)
            {
                if (m_hasTarFormat)
                {
                    return false;
                }
                if (!line.empty() && line.back() == '\r')
                {
                    line.remove_suffix(1);
                }

                // The extra verbosity prints the format selected by the reader, not the
                // filename extension or the compression wrapper. Require a tar dialect.
                constexpr auto formatPrefix = "Archive Format: "sv;
                constexpr auto compressionPrefix = ",  Compression: "sv;
                if (line.substr(0, formatPrefix.size()) == formatPrefix)
                {
                    line.remove_prefix(formatPrefix.size());
                    const auto separator = line.find(compressionPrefix);
                    if (separator == line.npos)
                    {
                        return false;
                    }
                    const auto format = line.substr(0, separator);
                    const auto compression = line.substr(separator + compressionPrefix.size());
                    m_hasTarFormat = (format == "POSIX ustar format" || format == "GNU tar format" ||
                        format == "POSIX pax interchange format" || format == "POSIX pax interchange format (Sun variant)" ||
                        format == "tar (non-POSIX)") && compression == m_compression;
                    return m_hasTarFormat;
                }

                // Accept only regular files and directories. Reject all links, including
                // hard links which can be displayed with regular-file permissions.
                const bool directory = !line.empty() && line.front() == 'd';
                if (++m_entryCount > PURE_FILES_MAX || line.size() < 11 ||
                    (!directory && line.front() != '-') || line[10] != ' ' ||
                    line.substr(1, 9).find_first_not_of("rwxstST-") != line.npos)
                {
                    return false;
                }
                line.remove_prefix(11);
                auto next = [&line]() -> std::string_view
                {
                    const auto start = line.find_first_not_of(' ');
                    if (start == line.npos)
                    {
                        return {};
                    }
                    line.remove_prefix(start);
                    const auto end = line.find(' ');
                    if (end == line.npos)
                    {
                        return {};
                    }
                    const auto token = line.substr(0, end);
                    line.remove_prefix(end + 1);
                    return token;
                };
                const auto links = next();
                if (!IsDecimal(links) || next() != "0" || next() != "0")
                {
                    return false;
                }
                const auto sizeField = next();
                uint64_t size = 0;
                if (sizeField.empty())
                {
                    return false;
                }
                const auto [end, error] = std::from_chars(sizeField.data(), sizeField.data() + sizeField.size(), size);
                if (error != std::errc{} || end != sizeField.data() + sizeField.size() ||
                    size > PURE_SIZE_MAX - m_totalSize || (directory && size != 0))
                {
                    return false;
                }

                // C locale: month, day, and either year or time. Do not trim the path.
                const auto month = next();
                const auto day = next();
                const auto yearOrTime = next();
                if (month.size() != 3 || month.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") != month.npos ||
                    day.size() > 2 || !IsDecimal(day) ||
                    !((yearOrTime.size() == 4 && IsDecimal(yearOrTime)) ||
                        (yearOrTime.size() == 5 && yearOrTime[2] == ':' &&
                            IsDecimal(yearOrTime.substr(0, 2)) && IsDecimal(yearOrTime.substr(3)))) ||
                    !IsSafeTarPath(line, directory))
                {
                    return false;
                }
                m_totalSize += size;
                return true;
            }

            static bool IsDecimal(std::string_view token)
            {
                return !token.empty() && token.find_first_not_of("0123456789") == token.npos;
            }

            std::string_view m_compression;
            std::string m_line;
            uint64_t m_entryCount = 0;
            uint64_t m_totalSize = 0;
            bool m_hasTarFormat = false;
        };

        std::wstring QuoteTarPath(const std::filesystem::path& path)
        {
            const auto& value = path.native();
            THROW_HR_IF(E_INVALIDARG, value.empty() || value.find(L'\"') != value.npos || value.find(L'\0') != value.npos);
            // Double trailing backslashes before the closing quote in Windows argv syntax.
            const auto trailing = value.size() - (value.find_last_not_of(L'\\') + 1);
            return L'\"' + value + std::wstring(trailing, L'\\') + L'\"';
        }

        HRESULT RunTar(const std::filesystem::path& systemDirectory, const std::wstring& args,
            IProgressCallback* progress, TarListing* listing = nullptr)
        {
            SECURITY_ATTRIBUTES security{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
            wil::unique_handle readPipe;
            wil::unique_handle writePipe;
            RETURN_IF_WIN32_BOOL_FALSE(CreatePipe(readPipe.put(), writePipe.put(), &security, 0));
            wil::unique_hfile input{ CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
            RETURN_LAST_ERROR_IF(!input);

            // Only inherit these handles, including when another thread has opened inheritable handles.
            HANDLE handles[] = { input.get(), writePipe.get() };
            SIZE_T attributeSize = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
            RETURN_HR_IF(E_UNEXPECTED, attributeSize == 0);
            std::vector<std::byte> storage(attributeSize);
            STARTUPINFOEXW startup{};
            startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            RETURN_IF_WIN32_BOOL_FALSE(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeSize));
            auto deleteAttributes = wil::scope_exit([&] { DeleteProcThreadAttributeList(startup.lpAttributeList); });
            RETURN_IF_WIN32_BOOL_FALSE(UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                handles, sizeof(handles), nullptr, nullptr));
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = input.get();
            startup.StartupInfo.hStdOutput = writePipe.get();
            startup.StartupInfo.hStdError = writePipe.get();

            // Keep the listing locale stable and do not inherit tar reader options from the environment.
            std::wstring environment = L"LC_ALL=C";
            environment += L'\0';
            environment += L"PATH=" + systemDirectory.native();
            environment += L'\0';
            environment += L"SystemRoot=" + systemDirectory.parent_path().native();
            environment += L'\0';

            const auto tar = systemDirectory / L"tar.exe";
            auto commandLine = QuoteTarPath(tar) + L' ' + args;
            wil::unique_process_information process;
            RETURN_IF_WIN32_BOOL_FALSE(CreateProcessW(tar.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, environment.data(),
                systemDirectory.c_str(), &startup.StartupInfo, &process));
            auto stopProcess = wil::scope_exit([&]
            {
                TerminateProcess(process.hProcess, ERROR_CANCELLED);
                WaitForSingleObject(process.hProcess, INFINITE);
            });
            writePipe.reset();
            IProgressCallback::CancelFunctionRemoval cancel;
            if (progress)
            {
                cancel = progress->SetCancellationFunction([&] { TerminateProcess(process.hProcess, ERROR_CANCELLED); });
                RETURN_HR_IF(E_ABORT, progress->IsCancelledBy(CancelReason::Any));
            }

            char buffer[4096];
            DWORD read = 0;
            while (ReadFile(readPipe.get(), buffer, sizeof(buffer), &read, nullptr))
            {
                // Diagnostics are deliberately merged into the listing, so even a warning
                // with a zero exit status cannot produce a successful validation.
                RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_DATA), !listing || !listing->Read({ buffer, read }));
            }
            RETURN_LAST_ERROR_IF(GetLastError() != ERROR_BROKEN_PIPE);
            RETURN_LAST_ERROR_IF(WaitForSingleObject(process.hProcess, INFINITE) != WAIT_OBJECT_0);
            stopProcess.release();

            DWORD exitCode = 0;
            RETURN_IF_WIN32_BOOL_FALSE(GetExitCodeProcess(process.hProcess, &exitCode));
            RETURN_HR_IF(E_ABORT, progress && progress->IsCancelledBy(CancelReason::Any));
            RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_DATA), exitCode != 0 || (listing && !listing->Complete()));
            return S_OK;
        }
    }

    HRESULT TryExtractTarArchive(const std::filesystem::path& archivePath, std::filesystem::path& extractedPath, IProgressCallback* progress) try
    {
        wchar_t systemDirectory[MAX_PATH];
        const auto length = GetSystemDirectoryW(systemDirectory, ARRAYSIZE(systemDirectory));
        RETURN_LAST_ERROR_IF(length == 0);
        RETURN_HR_IF(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER), length >= ARRAYSIZE(systemDirectory));
        const auto source = std::filesystem::absolute(archivePath);

        // Deny writes and replacement to the archive until both invocations finish.
        wil::unique_hfile archive{ CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
        RETURN_LAST_ERROR_IF(!archive);

        std::string_view compression;
        RETURN_IF_FAILED(CheckTarHeader(source, compression));
        TarListing listing{ compression };
        // Override owner names because bsdtar prints them verbatim in verbose mode.
        RETURN_IF_FAILED(RunTar(systemDirectory, L"-tvvv --uid 0 --gid 0 -f " + QuoteTarPath(source), progress, &listing));
        // Keep the directory name short for deeply nested installers. Claim it atomically so
        // even a short GUID collision cannot reuse (or clean up) an existing directory.
        constexpr int maxAttempts = 8;
        std::filesystem::path destination;
        for (int attempt = 1; attempt <= maxAttempts; ++attempt)
        {
            destination = source.parent_path() / (L"tar-" + Utility::CreateNewGuidNameWString().substr(0, 8));
            if (CreateDirectoryW(destination.c_str(), nullptr))
            {
                break;
            }

            const auto error = GetLastError();
            RETURN_HR_IF(HRESULT_FROM_WIN32(error), error != ERROR_ALREADY_EXISTS || attempt == maxAttempts);
        }
        auto removePartialExtraction = wil::scope_exit([&] { RemoveExtractionDirectory(destination); });
        RETURN_IF_FAILED(RunTar(systemDirectory, L"-xkf " + QuoteTarPath(source) +
            L" --no-same-owner --no-same-permissions --no-acls --no-fflags --no-xattrs -C " + QuoteTarPath(destination), progress));
        extractedPath = std::move(destination);
        removePartialExtraction.release();
        return S_OK;
    }
    CATCH_RETURN();

    void RemoveExtractionDirectory(const std::filesystem::path& path) noexcept try
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        if (error)
        {
            AICLI_LOG(Core, Warning, << "Failed to remove tar extraction directory " << path << ": " << error.message());
        }
    }
    CATCH_LOG();

#ifndef AICLI_DISABLE_TEST_HOOKS
    bool TestHook_ValidateTarListing(std::string_view listing)
    {
        TarListing parser{ "gzip" };
        return parser.Read(listing) && parser.Complete();
    }

    static bool* s_ScanArchiveResult_TestHook_Override = nullptr;
    static bool* s_ScanArchiveCalled_TestHook_Signal = nullptr;

    void TestHook_SetScanArchiveResult_Override(bool* status)
    {
        s_ScanArchiveResult_TestHook_Override = status;
    }

    void TestHook_SetScanArchiveCalled_Signal(bool* status)
    {
        s_ScanArchiveCalled_TestHook_Signal = status;
    }
#endif

    bool ScanZipFile(const std::filesystem::path& zipPath)
    {
#ifndef AICLI_DISABLE_TEST_HOOKS
        if (s_ScanArchiveCalled_TestHook_Signal)
        {
            *s_ScanArchiveCalled_TestHook_Signal = true;
        }

        if (s_ScanArchiveResult_TestHook_Override)
        {
            return *s_ScanArchiveResult_TestHook_Override;
        }
#endif

        std::ifstream instream{ zipPath, std::ios::in | std::ios::binary };
        std::vector<uint8_t> data{ { std::istreambuf_iterator<char>{ instream } }, std::istreambuf_iterator<char>{} };

        uint8_t* buffer = &data[0];
        uint64_t flag = 0;
        int scanResult = pure_zip(buffer, data.size(), flag);

        return scanResult == 0;
    }
}
