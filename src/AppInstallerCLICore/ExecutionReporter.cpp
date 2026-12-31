// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "ExecutionReporter.h"
#include "JsonOutput.h"
#include "ExecutionArgs.h"
#include <AppInstallerErrors.h>
#include <AppInstallerStrings.h>
#include <charconv>
#include <deque>
#include <sstream>
#include <json/json.h>
#include <limits>


namespace AppInstaller::CLI::Execution
{
    using namespace Settings;
    using namespace VirtualTerminal;

#ifndef AICLI_DISABLE_TEST_HOOKS
    using ReadConsoleFunction = std::function<BOOL(wchar_t*, DWORD, DWORD*)>;
    static ReadConsoleFunction* s_readConsoleOverride = nullptr;

    void TestHook_SetReadConsole_Override(ReadConsoleFunction* value)
    {
        s_readConsoleOverride = value;
    }
#endif

    const Sequence& HelpCommandEmphasis = TextFormat::Foreground::Bright;
    const Sequence& HelpArgumentEmphasis = TextFormat::Foreground::Bright;
    const Sequence& ManifestInfoEmphasis = TextFormat::Foreground::Bright;
    const Sequence& SourceInfoEmphasis = TextFormat::Foreground::Bright;
    const Sequence& NameEmphasis = TextFormat::Foreground::BrightCyan;
    const Sequence& IdEmphasis = TextFormat::Foreground::BrightCyan;
    const Sequence& UrlEmphasis = TextFormat::Foreground::BrightBlue;
    const Sequence& PromptEmphasis = TextFormat::Foreground::Bright;
    const Sequence& ConvertToUpgradeFlowEmphasis = TextFormat::Foreground::BrightYellow;
    const Sequence& ConfigurationIntentEmphasis = TextFormat::Foreground::Bright;
    const Sequence& ConfigurationUnitEmphasis = TextFormat::Foreground::BrightCyan;
    const Sequence& AuthenticationEmphasis = TextFormat::Foreground::BrightYellow;

    namespace
    {
        BOOL ReadConsoleChunk(wchar_t* buffer, DWORD size, DWORD* charactersRead)
        {
#ifndef AICLI_DISABLE_TEST_HOOKS
            if (s_readConsoleOverride)
            {
                return (*s_readConsoleOverride)(buffer, size, charactersRead);
            }
#endif
            return ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), buffer, size, charactersRead, nullptr);
        }

        DWORD GetStdHandleType(DWORD stdHandle)
        {
            DWORD result = FILE_TYPE_UNKNOWN;

            HANDLE handle = GetStdHandle(stdHandle);
            if (handle != INVALID_HANDLE_VALUE && handle != NULL)
            {
                result = GetFileType(handle);
            }

            return result;
        }
    }

    Reporter::Reporter() :
        Reporter(std::cout, std::cin)
    {
        m_outStreamFileType = GetStdHandleType(STD_OUTPUT_HANDLE);
        m_inStreamFileType = GetStdHandleType(STD_INPUT_HANDLE);
        DWORD mode = 0;
        m_consoleStreams = GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) &&
            GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
    }

    Reporter::Reporter(std::ostream& outStream, std::istream& inStream) :
        Reporter(std::make_shared<BaseStream>(outStream, true, ConsoleModeRestore::Instance().IsVTEnabled()), inStream)
    {
        SetProgressSink(this);
    }

    Reporter::Reporter(std::shared_ptr<BaseStream> outStream, std::istream& inStream) :
        m_out(outStream),
        m_in(inStream)
    {
        // Only create spinner and progress bar when stdout is attached to a console.
        // When output is redirected to a file or pipe, suppress all progress output
        // so it does not appear in the redirected stream.
        if (GetConsoleWidth().has_value())
        {
            auto sixelSupported = [&]() { return SixelsSupported(); };
            m_spinner = IIndefiniteSpinner::CreateForStyle(*m_out, ConsoleModeRestore::Instance().IsVTEnabled(), VisualStyle::Accent, sixelSupported);
            m_progressBar = IProgressBar::CreateForStyle(*m_out, ConsoleModeRestore::Instance().IsVTEnabled(), VisualStyle::Accent, sixelSupported);
        }

        SetProgressSink(this);
    }

    Reporter::~Reporter()
    {
        this->CloseOutputStream();
    }

    Reporter::Reporter(const Reporter& other, clone_t) :
        Reporter(other.m_out, other.m_in)
    {
        m_outStreamFileType = other.m_outStreamFileType;
        m_inStreamFileType = other.m_inStreamFileType;
        m_consoleStreams = other.m_consoleStreams;

        SetChannel(other.m_channel);
        m_diagnostics = other.m_diagnostics;

        if (other.m_style.has_value())
        {
            SetStyle(*other.m_style);
        }
    }

    std::optional<PrimaryDeviceAttributes> Reporter::GetPrimaryDeviceAttributes()
    {
        if (ConsoleModeRestore::Instance().IsVTEnabled())
        {
            return PrimaryDeviceAttributes{ m_out->Get(), m_in };
        }
        else
        {
            return std::nullopt;
        }
    }

    struct Reporter::JsonDiagnostics
    {
        struct Message
        {
            std::ostringstream Text;
            BaseStream Stream{ Text, true, false };
        };

        struct Warning : Message
        {
            std::string Code;
            std::string Source;
        };

        // OutputStream holds a reference to its BaseStream across subsequent warnings.
        std::deque<Warning> Warnings;
        Message Error;
        ::Json::Value Arguments;
        ::Json::Value Result;
        bool Compact = false;
        bool Truncated = false;
    };

    void Reporter::ReportSourceWarning(Resource::StringId id, std::string_view source)
    {
        GetOutputStream(Level::Warning, id, source) << id(Utility::LocIndView{ source }) << std::endl;
    }

    OutputStream Reporter::GetOutputStream(Level level, Resource::StringId id, std::string_view source)
    {
        // If the level is not enabled, return a default stream which is disabled
        if (WI_AreAllFlagsClear(m_enabledLevels, level))
        {
            return OutputStream(*m_out, false, false);
        }

        if (m_diagnostics && level == Level::Error)
        {
            return OutputStream(m_diagnostics->Error.Stream, true, false);
        }
        if (m_diagnostics && level == Level::Warning)
        {
            auto& warning = m_diagnostics->Warnings.emplace_back();
            warning.Code = Utility::ConvertToUTF8(id);
            warning.Source = source;
            return OutputStream(warning.Stream, true, false);
        }

        OutputStream result = GetBasicOutputStream();

        switch (level)
        {
        case Level::Verbose:
            result.AddFormat(TextFormat::Default);
            break;
        case Level::Info:
            result.AddFormat(TextFormat::Default);
            break;
        case Level::Warning:
            result.AddFormat(TextFormat::Foreground::BrightYellow);
            break;
        case Level::Error:
            result.AddFormat(TextFormat::Foreground::BrightRed);
            break;
        default:
            THROW_HR(E_UNEXPECTED);
        }

        return result;
    }

    OutputStream Reporter::GetBasicOutputStream()
    {
        return { *m_out, m_channel == Channel::Output };
    }

    void Reporter::SetChannel(Channel channel)
    {
        m_channel = channel;
        m_diagnostics.reset();

        if (m_channel != Channel::Output)
        {
            // Disable progress for non-output channels
            m_spinner.reset();
            m_progressBar.reset();
        }
    }

    void Reporter::SetJsonOutput(const Args& args)
    {
        if (!m_diagnostics)
        {
            SetChannel(Channel::Json);
            m_diagnostics = std::make_shared<JsonDiagnostics>();
            m_diagnostics->Arguments = GetJsonArguments(args);
            m_diagnostics->Compact = args.Contains(Args::Type::JsonCompact);
        }
    }

    namespace
    {
        std::string SerializeJson(const ::Json::Value& value, bool prettyPrint)
        {
            ::Json::StreamWriterBuilder writer;
            writer["indentation"] = prettyPrint ? "  " : "";
            writer["enableYAMLCompatibility"] = prettyPrint;
            writer["commentStyle"] = "None";
            writer["emitUTF8"] = true;
            return ::Json::writeString(writer, value);
        }
    }

    void Reporter::SetJsonResult(const char* key, ::Json::Value value)
    {
        m_diagnostics->Result[key] = std::move(value);
    }

    void Reporter::ReportSearchTruncation()
    {
        if (m_diagnostics && !m_diagnostics->Truncated)
        {
            m_diagnostics->Truncated = true;
            ReportWarning(Resource::String::SearchTruncated);
        }
    }

    void Reporter::CompleteJsonOutput(std::string_view command, HRESULT result)
    {
        if (!m_diagnostics)
        {
            return;
        }

        if (command.substr(0, 5) == "root:")
        {
            command.remove_prefix(5);
        }
        std::string name{ command };
        std::replace(name.begin(), name.end(), ':', ' ');

        ::Json::Value document{ ::Json::objectValue };
        document["$schema"] = "urn:winget:cli-output:" + std::string{ JsonSchemaVersion };
        document["schemaVersion"] = std::string{ JsonSchemaVersion };
        document["command"] = name;
        document["arguments"] = std::move(m_diagnostics->Arguments);
        auto& data = document["result"];
        data = std::move(m_diagnostics->Result);
        if (data.isMember("packages") || m_diagnostics->Truncated)
        {
            data["truncated"] = m_diagnostics->Truncated;
        }

        auto& warnings = document["warnings"];
        warnings = ::Json::arrayValue;
        for (const auto& warning : m_diagnostics->Warnings)
        {
            auto message = Utility::Trim(warning.Text.str());
            if (!message.empty())
            {
                ::Json::Value item{ ::Json::objectValue };
                item["message"] = std::move(message);
                item["code"] = warning.Code.empty() ? "Warning" : warning.Code;
                AddOptionalJsonString(item, "source", warning.Source);
                warnings.append(std::move(item));
            }
        }

        auto& error = document["error"];
        if (FAILED(result))
        {
            auto message = Utility::Trim(m_diagnostics->Error.Text.str());
            error["hresult"] = static_cast<::Json::Int>(result);
            error["message"] = message.empty() ? GetUserPresentableMessage(result) : std::move(message);
        }

        WriteJson(document, !m_diagnostics->Compact);
    }

    void Reporter::WriteJson(const ::Json::Value& value, bool prettyPrint)
    {
        const auto serialized = SerializeJson(value, prettyPrint);
        if (prettyPrint && m_channel == Channel::Json && m_consoleStreams &&
            m_style != VisualStyle::NoVT && ConsoleModeRestore::Instance().IsVTEnabled())
        {
            if (auto colored = TryFormatJsonWithJq(serialized))
            {
                Json() << *colored << std::flush;
                return;
            }
        }

        Json() << serialized << '\n' << std::flush;
    }

    void Reporter::SetStyle(VisualStyle style)
    {
        m_style = style;

        if (m_channel == Channel::Output && GetConsoleWidth().has_value())
        {
            auto sixelSupported = [&]() { return SixelsSupported(); };
            m_spinner = IIndefiniteSpinner::CreateForStyle(*m_out, ConsoleModeRestore::Instance().IsVTEnabled(), style, sixelSupported);
            m_progressBar = IProgressBar::CreateForStyle(*m_out, ConsoleModeRestore::Instance().IsVTEnabled(), style, sixelSupported);
        }

        if (style == VisualStyle::NoVT)
        {
            m_out->SetVTEnabled(false);
        }
    }

    std::istream& Reporter::RawInputStream()
    {
        return m_in;
    }

    bool Reporter::InputStreamIsInteractive() const
    {
        AICLI_LOG(CLI, Verbose, << "Reporter::m_inStreamFileType is " << m_inStreamFileType);
        return m_inStreamFileType == FILE_TYPE_CHAR;
    }

    bool Reporter::CanPrompt(Level level)
    {
        return m_consoleStreams && GetOutputStream(level).IsEnabled();
    }

    std::optional<std::string> Reporter::ReadLine(std::function<bool()> isCancelled)
    {
        THROW_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_STATE), !m_consoleStreams);

        if (isCancelled && isCancelled())
        {
            return std::nullopt;
        }

        wil::unique_handle inputThread;
        THROW_IF_WIN32_BOOL_FALSE(DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
            inputThread.put(), THREAD_TERMINATE, FALSE, 0));

        std::string response;
        bool readSucceeded = false;
        DWORD readError = ERROR_SUCCESS;
        ProgressCallback progress;
        wil::unique_event readCompleted{ wil::EventOptions::ManualReset };
        wil::unique_event cancellationCompleted{ wil::EventOptions::ManualReset };
        auto cancellation = progress.SetCancellationFunction([&]()
        {
            // Retry until the read ends to cover cancellation immediately before it starts.
            while (!readCompleted.wait(10))
            {
                if (!CancelSynchronousIo(inputThread.get()))
                {
                    DWORD error = GetLastError();
                    if (error != ERROR_NOT_FOUND)
                    {
                        LOG_WIN32(error);
                    }
                }
            }
            cancellationCompleted.SetEvent();
        });
        SetProgressCallback(&progress);
        {
            auto unregister = wil::scope_exit([&]()
            {
                readCompleted.SetEvent();
                SetProgressCallback(nullptr);
            });
            if (!isCancelled || !isCancelled())
            {
                if (m_inStreamFileType == FILE_TYPE_CHAR)
                {
                    std::wstring consoleResponse;
                    do
                    {
                        wchar_t buffer[256];
                        DWORD charactersRead = 0;
                        SetLastError(ERROR_SUCCESS);
                        // The CRT loses ERROR_OPERATION_ABORTED when Ctrl+C ends a console read.
                        bool succeeded = ReadConsoleChunk(buffer, ARRAYSIZE(buffer), &charactersRead);
                        readError = GetLastError();
                        readSucceeded = succeeded && charactersRead != 0;
                        if (!readSucceeded || readError == ERROR_OPERATION_ABORTED)
                        {
                            break;
                        }
                        consoleResponse.append(buffer, charactersRead);
                    } while (consoleResponse.back() != L'\n');
                    if (readError == ERROR_OPERATION_ABORTED)
                    {
                        readCompleted.SetEvent();
                        // The console read can end before the Ctrl+C handler records cancellation.
                        if (!isCancelled || !isCancelled())
                        {
                            cancellationCompleted.wait();
                        }
                    }
                    response = Utility::ConvertToUTF8(consoleResponse);
                    readSucceeded = readSucceeded && response.find('\x1a') == std::string::npos;
                }
                else
                {
                    SetLastError(ERROR_SUCCESS);
                    readSucceeded = static_cast<bool>(std::getline(m_in, response));
                    readError = GetLastError();
                }
            }
        }
        if (progress.IsCancelledBy(CancelReason::Any) || (isCancelled && isCancelled()) || readError == ERROR_OPERATION_ABORTED)
        {
            return std::nullopt;
        }
        THROW_HR_IF(APPINSTALLER_CLI_ERROR_PROMPT_INPUT_ERROR, !readSucceeded);
        return response;
    }

    std::optional<uint64_t> Reporter::PromptForIntegerResponse(Resource::LocString message, Level level,
        Resource::LocString invalid, std::function<bool()> isCancelled)
    {
        return PromptForIntegerResponseWithinRange(std::move(message), 0, std::numeric_limits<uint64_t>::max(),
            level, std::move(invalid), std::move(isCancelled));
    }

    std::optional<uint64_t> Reporter::PromptForIntegerResponseWithinRange(Resource::LocString message, uint64_t minimum, uint64_t maximum,
        Level level, Resource::LocString invalid, std::function<bool()> isCancelled)
    {
        THROW_HR_IF(E_INVALIDARG, minimum > maximum);

        if (!CanPrompt(level))
        {
            AICLI_LOG(CLI, Verbose, << "Skipping integer prompt. Console streams or output are unavailable.");
            return std::nullopt;
        }

        auto out = GetOutputStream(level);
        for (;;)
        {
            if (isCancelled && isCancelled())
            {
                return std::nullopt;
            }

            out << message << ' ' << std::flush;
            auto response = ReadLine(isCancelled);
            if (!response || (isCancelled && isCancelled()))
            {
                return std::nullopt;
            }

            Utility::Trim(*response);
            uint64_t value = 0;
            auto result = std::from_chars(response->data(), response->data() + response->size(), value);
            if (result.ec == std::errc{} && result.ptr == response->data() + response->size() && value >= minimum && value <= maximum)
            {
                return value;
            }

            out << invalid << std::endl;
        }
    }

    bool Reporter::PromptForBoolResponse(Resource::LocString message, Level level, bool resultIfDisabled)
    {
        auto out = GetOutputStream(level);

        if (!out.IsEnabled())
        {
            return resultIfDisabled;
        }

        const std::vector<BoolPromptOption> options
        {
            BoolPromptOption{ Resource::String::PromptOptionYes, 'Y', true },
            BoolPromptOption{ Resource::String::PromptOptionNo, 'N', false },
        };

        out << message << std::endl;

        // Try prompting until we get a recognized option
        for (;;)
        {
            // Output all options
            for (size_t i = 0; i < options.size(); ++i)
            {
                out << PromptEmphasis << "[" + options[i].Hotkey.get() + "] " + options[i].Label.get();

                if (i + 1 == options.size())
                {
                    out << PromptEmphasis << ": ";
                }
                else
                {
                    out << "  ";
                }
            }

            // Read the response
            std::string response;
            if (!std::getline(m_in, response))
            {
                THROW_HR(APPINSTALLER_CLI_ERROR_PROMPT_INPUT_ERROR);
            }

            // Find the matching option ignoring whitespace
            Utility::Trim(response);
            for (const auto& option : options)
            {
                if (Utility::CaseInsensitiveEquals(response, option.Label) ||
                    Utility::CaseInsensitiveEquals(response, option.Hotkey))
                {
                    return option.Value;
                }
            }
        }
    }

    void Reporter::PromptForEnter(Level level)
    {
        auto out = GetOutputStream(level);
        if (!out.IsEnabled())
        {
            return;
        }

        out << std::endl << Resource::String::PressEnterToContinue << std::endl;
        m_in.get();
    }

    std::filesystem::path Reporter::PromptForPath(Resource::LocString message, Level level, std::filesystem::path resultIfDisabled)
    {
        auto out = GetOutputStream(level);

        if (!out.IsEnabled())
        {
            return resultIfDisabled;
        }

        // Try prompting until we get a valid answer
        for (;;)
        {
            out << message << ' ';

            // Read the response
            std::string response;
            if (!std::getline(m_in, response))
            {
                THROW_HR(APPINSTALLER_CLI_ERROR_PROMPT_INPUT_ERROR);
            }

            // Validate the path
            std::filesystem::path path{ response };
            if (path.is_absolute())
            {
                return path;
            }
        }

    }

    void Reporter::ShowIndefiniteProgress(bool running)
    {
        if (m_spinner)
        {
            if (running)
            {
                m_spinner->ShowSpinner();
            }
            else
            {
                m_spinner->StopSpinner();
            }
        }
    }

    void Reporter::OnProgress(uint64_t current, uint64_t maximum, ProgressType type)
    {
        ShowIndefiniteProgress(false);
        if (m_progressBar)
        {
            m_progressBar->ShowProgress(current, maximum, type);
        }
    }

    void Reporter::SetProgressMessage(std::string_view message)
    {
        if (m_spinner)
        {
            m_spinner->SetMessage(message);
        }
    }

    void Reporter::BeginProgress()
    {
        GetBasicOutputStream() << VirtualTerminal::Cursor::Visibility::DisableShow;
        ShowIndefiniteProgress(true);
    };

    void Reporter::EndProgress(bool hideProgressWhenDone)
    {
        ShowIndefiniteProgress(false);
        if (m_progressBar)
        {
            m_progressBar->EndProgress(hideProgressWhenDone);
        }
        SetProgressMessage({});
        GetBasicOutputStream() << VirtualTerminal::Cursor::Visibility::EnableShow;
    };

    Reporter::AsyncProgressScope::AsyncProgressScope(Reporter& reporter, IProgressSink* sink, bool hideProgressWhenDone) :
        m_reporter(reporter), m_callback(sink)
    {
        reporter.SetProgressCallback(&m_callback);
        sink->BeginProgress();
        m_hideProgressWhenDone = hideProgressWhenDone;
    }

    Reporter::AsyncProgressScope::~AsyncProgressScope()
    {
        m_reporter.get().SetProgressCallback(nullptr);
        m_callback.GetSink()->EndProgress(m_hideProgressWhenDone);
    }

    ProgressCallback& Reporter::AsyncProgressScope::Callback()
    {
        return m_callback;
    }

    IProgressCallback* Reporter::AsyncProgressScope::operator->()
    {
        return &m_callback;
    }

    bool Reporter::AsyncProgressScope::HideProgressWhenDone() const
    {
        return m_hideProgressWhenDone;
    }

    void Reporter::AsyncProgressScope::HideProgressWhenDone(bool value)
    {
        m_hideProgressWhenDone.store(value);
    }

    std::unique_ptr<Reporter::AsyncProgressScope> Reporter::BeginAsyncProgress(bool hideProgressWhenDone)
    {
        return std::make_unique<AsyncProgressScope>(*this, m_progressSink.load(), hideProgressWhenDone);
    }

    void Reporter::SetProgressCallback(ProgressCallback* callback)
    {
        auto lock = m_progressCallbackLock.lock_exclusive();
        // Attempting two progress operations at the same time; not supported.
        THROW_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_STATE), m_progressCallback != nullptr && callback != nullptr);
        m_progressCallback = callback;
    }

    void Reporter::CancelInProgressTask(bool force, CancelReason reason)
    {
        // TODO: Maybe ask the user if they really want to cancel?
        UNREFERENCED_PARAMETER(force);
        auto lock = m_progressCallbackLock.lock_shared();
        ProgressCallback* callback = m_progressCallback.load();
        if (callback)
        {
            if (!callback->IsCancelledBy(CancelReason::Any))
            {
                callback->SetProgressMessage(Resource::String::CancellingOperation());
                callback->Cancel(reason);
            }
        }
    }

    void Reporter::CloseOutputStream(bool forceDisable)
    {
        if (forceDisable)
        {
            m_out->Disable();
        }
        m_out->RestoreDefault();
    }

    void Reporter::SetLevelMask(Level reporterLevel, bool setEnabled) {

        if (setEnabled)
        {
            WI_SetAllFlags(m_enabledLevels, reporterLevel);
        }
        else
        {
            WI_ClearAllFlags(m_enabledLevels, reporterLevel);
        }
    }

    bool Reporter::SixelsSupported()
    {
        auto attributes = GetPrimaryDeviceAttributes();
        return (attributes ? attributes->Supports(PrimaryDeviceAttributes::Extension::Sixel) : false);
    }

    bool Reporter::SixelsEnabled()
    {
        return Settings::User().Get<Settings::Setting::EnableSixelDisplay>() && SixelsSupported();
    }
}
