// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "JsonOutput.h"
#include "Argument.h"
#include <winget/Runtime.h>
#include <wil/win32_helpers.h>
#include <filesystem>
#include <sstream>

namespace AppInstaller::CLI
{
    Json::Value GetJsonArguments(const Execution::Args& args)
    {
        using Type = Execution::Args::Type;
        Json::Value result{ Json::objectValue };
        for (auto type : args.GetTypes())
        {
            auto& values = result[std::string{ ArgumentCommon::ForType(type).Name }];
            values = Json::arrayValue;

            // Only echo known query values. Headers, account names and proxies may contain credentials.
            switch (type)
            {
            case Type::Query:
            case Type::MultiQuery:
            case Type::Id:
            case Type::Name:
            case Type::Moniker:
            case Type::Command:
            case Type::Tag:
            case Type::Source:
            case Type::SourceName:
            case Type::Count:
            case Type::Version:
            case Type::Channel:
            case Type::Sort:
            case Type::Locale:
            case Type::OutputLocale:
            case Type::InstallScope:
            case Type::InstallArchitecture:
            case Type::InstallerArchitecture:
            case Type::InstallerType:
            case Type::AuthenticationMode:
                for (const auto& value : *args.GetArgs(type))
                {
                    values.append(value);
                }
                break;
            default:
                if (args.GetCount(type))
                {
                    values.append("<redacted>");
                }
                break;
            }
        }
        return result;
    }

    namespace
    {
        std::filesystem::path FindJq()
        {
            // Search only absolute PATH entries so the working directory cannot supply jq.
            auto path = wil::TryGetEnvironmentVariableW(L"PATH");
            if (!path)
            {
                return {};
            }

            std::wistringstream paths{ path.get() };
            std::wstring directory;
            while (std::getline(paths, directory, L';'))
            {
                std::filesystem::path candidate{ directory };
                if (candidate.is_absolute())
                {
                    candidate /= L"jq.exe";
                    std::error_code ec;
                    if (std::filesystem::is_regular_file(candidate, ec))
                    {
                        return candidate;
                    }
                }
            }

            return {};
        }

        void StartJq(const std::filesystem::path& executable, wil::unique_process_information& process,
            wil::unique_handle& input, wil::unique_handle& output)
        {
            wil::unique_handle childInput, childOutput;
            THROW_IF_WIN32_BOOL_FALSE(CreatePipe(childInput.put(), input.put(), nullptr, 0));
            THROW_IF_WIN32_BOOL_FALSE(CreatePipe(output.put(), childOutput.put(), nullptr, 0));
            wil::unique_hfile errors{ CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr) };
            THROW_LAST_ERROR_IF(!errors);

            // Restrict inheritance to jq's three standard handles.
            HANDLE handles[]{ childInput.get(), childOutput.get(), errors.get() };
            for (HANDLE handle : handles)
            {
                THROW_IF_WIN32_BOOL_FALSE(SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT));
            }

            SIZE_T size = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
            std::vector<BYTE> storage(size);
            STARTUPINFOEXW startup{};
            startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            THROW_IF_WIN32_BOOL_FALSE(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size));
            auto cleanup = wil::scope_exit([&]() { DeleteProcThreadAttributeList(startup.lpAttributeList); });
            THROW_IF_WIN32_BOOL_FALSE(UpdateProcThreadAttribute(startup.lpAttributeList, 0,
                PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr));

            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = childInput.get();
            startup.StartupInfo.hStdOutput = childOutput.get();
            startup.StartupInfo.hStdError = errors.get();
            wchar_t command[] = L"jq.exe -C -b .";
            THROW_IF_WIN32_BOOL_FALSE(CreateProcessW(executable.c_str(), command, nullptr, nullptr, TRUE,
                EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr, &startup.StartupInfo, &process));
        }
    }

    std::optional<std::string> TryFormatJsonWithJq(std::string_view input)
    try
    {
        if (GetEnvironmentVariableW(L"NO_COLOR", nullptr, 0) > 1 || Runtime::IsRunningAsAdminOrSystem() || input.size() > MAXDWORD)
        {
            return std::nullopt;
        }

        auto executable = FindJq();
        if (executable.empty())
        {
            return std::nullopt;
        }

        wil::unique_handle inputPipe, outputPipe;
        wil::unique_process_information process;
        StartJq(executable, process, inputPipe, outputPipe);

        // Drain output while writing input. Terminate a stalled formatter before joining either worker.
        std::future<bool> sent;
        std::future<std::string> received;
        auto stop = wil::scope_exit([&]() { TerminateProcess(process.hProcess, ERROR_CANCELLED); });
        sent = std::async(std::launch::async, [input, pipe = std::move(inputPipe)]() mutable
        {
            DWORD written = 0;
            bool success = WriteFile(pipe.get(), input.data(), static_cast<DWORD>(input.size()), &written, nullptr) && written == input.size();
            pipe.reset();
            return success;
        });
        received = std::async(std::launch::async, [pipe = std::move(outputPipe)]()
        {
            std::string result;
            char buffer[8192];
            DWORD count = 0;
            while (ReadFile(pipe.get(), buffer, sizeof(buffer), &count, nullptr))
            {
                result.append(buffer, count);
            }
            THROW_LAST_ERROR_IF(GetLastError() != ERROR_BROKEN_PIPE);
            return result;
        });

        if (WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0)
        {
            stop.release();
            DWORD exitCode = 0;
            if (GetExitCodeProcess(process.hProcess, &exitCode) && exitCode == 0 && sent.get())
            {
                auto result = received.get();
                if (!result.empty())
                {
                    return result;
                }
            }
        }

        return std::nullopt;
    }
    catch (...)
    {
        LOG_CAUGHT_EXCEPTION();
        return std::nullopt;
    }
}
