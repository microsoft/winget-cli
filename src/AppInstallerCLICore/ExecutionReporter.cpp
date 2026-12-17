// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "ExecutionReporter.h"
#include <AppInstallerErrors.h>
#include <charconv>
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
    }

    Reporter::Reporter() :
        Reporter(std::cout, std::cin)
    {
        m_outStreamFileType = GetStandardHandleType(STD_OUTPUT_HANDLE);
        m_inStreamFileType = GetStandardHandleType(STD_INPUT_HANDLE);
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
        m_outputEncoding = other.m_outputEncoding;

        SetChannel(other.m_channel);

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

    OutputStream Reporter::GetOutputStream(Level level)
    {
        // If the level is not enabled, return a default stream which is disabled
        if (WI_AreAllFlagsClear(m_enabledLevels, level))
        {
            return OutputStream(*m_out, false, false);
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
        ApplyOutputEncoding();
        return { *m_out, m_channel == Channel::Output };
    }

    void Reporter::ApplyOutputEncoding()
    {
        if (m_outputEncoding)
        {
            // Machine readable channels must stay UTF-8 for the consumers that parse them.
            m_outputEncoding->SetMachineReadable(m_channel != Channel::Output);
        }
    }

    void Reporter::SetChannel(Channel channel)
    {
        m_channel = channel;

        ApplyOutputEncoding();

        if (m_channel != Channel::Output)
        {
            // Disable progress for non-output channels
            m_spinner.reset();
            m_progressBar.reset();
        }
    }

    void Reporter::InitializeOutputEncoding()
    {
        if (m_consoleCodePage)
        {
            return;
        }

        // The console is switched to UTF-8 so that the CLI can write UTF-8 to it. A console host
        // that reads this process's redirected output decodes it with the code page that was
        // active before the switch, because it chose that code page before this process ran.
        m_consoleCodePage = std::make_unique<ConsoleOutputCPRestore>(CP_UTF8);

        // The standard output handle type decides whether anyone decodes the output, and the
        // reporter is the one place that decides that for the conversion.
        m_outputEncoding = std::make_shared<RedirectedOutputEncoding>(
            m_out->Get(), m_outStreamFileType, GetOutputCodePage(Settings::User().Get<Setting::OutputEncoding>()));

        ApplyOutputEncoding();
    }

    UINT Reporter::GetOutputCodePage(OutputEncoding encoding) const
    {
        // UTF-8 is what the CLI writes before any conversion. "console" means the code page that
        // decodes the output, which only differs from UTF-8 while standard output is a pipe.
        if (encoding == OutputEncoding::Utf8 || !m_consoleCodePage)
        {
            return CP_UTF8;
        }

        return m_consoleCodePage->PreviousCodePage();
    }

    void Reporter::UpdateOutputEncoding(OutputEncoding encoding)
    {
        if (!m_outputEncoding)
        {
            return;
        }

        m_outputEncoding->SetConsumerCodePage(GetOutputCodePage(encoding));
        ApplyOutputEncoding();
    }

    void Reporter::SetOutputEncoding(std::shared_ptr<RedirectedOutputEncoding> outputEncoding)
    {
        m_outputEncoding = std::move(outputEncoding);

        ApplyOutputEncoding();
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
