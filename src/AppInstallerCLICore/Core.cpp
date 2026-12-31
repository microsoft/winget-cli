// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "Public/AppInstallerCLICore.h"
#include "Commands/CompleteCommand.h"
#include "Commands/RootCommand.h"
#include "ExecutionContext.h"
#include "Workflows/WorkflowBase.h"
#include <winget/AdminSettings.h>
#include <winget/UserSettings.h>
#include <winget/NetworkSettings.h>
#include "Commands/InstallCommand.h"
#include "COMContext.h"
#include <AppInstallerFileLogger.h>
#include <winget/OutputDebugStringLogger.h>
#include <winget/Resources.h>
#include "Public/ShutdownMonitoring.h"
#include "JsonOutput.h"

#ifndef AICLI_DISABLE_TEST_HOOKS
#include <winget/Debugging.h>
#endif

using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace AppInstaller::CLI;
using namespace AppInstaller::Utility::literals;

namespace AppInstaller::CLI
{
    namespace
    {
        // RAII class to restore the console output codepage.
        struct ConsoleOutputCPRestore
        {
            ConsoleOutputCPRestore(UINT cpToChangeTo)
            {
                m_previousCP = GetConsoleOutputCP();
                LOG_LAST_ERROR_IF(!SetConsoleOutputCP(cpToChangeTo));
            }

            ~ConsoleOutputCPRestore()
            {
                SetConsoleOutputCP(m_previousCP);
            }

            ConsoleOutputCPRestore(const ConsoleOutputCPRestore&) = delete;
            ConsoleOutputCPRestore& operator=(const ConsoleOutputCPRestore&) = delete;

            ConsoleOutputCPRestore(ConsoleOutputCPRestore&&) = delete;
            ConsoleOutputCPRestore& operator=(ConsoleOutputCPRestore&&) = delete;

        private:
            UINT m_previousCP = 0;
        };

        void __CRTDECL abort_signal_handler(int)
        {
#ifndef AICLI_DISABLE_TEST_HOOKS
            if (Settings::User().Get<Settings::Setting::EnableSelfInitiatedMinidump>())
            {
                Debugging::WriteMinidump();
            }
#endif

            std::_Exit(APPINSTALLER_CLI_ERROR_INTERNAL_ERROR);
        }

        wil::slim_event_manual_reset& GetMainWaitEvent()
        {
            static wil::slim_event_manual_reset s_mainWait;
            return s_mainWait;
        }

        void WaitOnMainWaitEvent()
        {
            GetMainWaitEvent().wait(5000);
        }

        void RegisterShutdownBlocker()
        {
            ShutdownMonitoring::ServerShutdownSynchronization::ComponentSystem main{};
            main.Wait = WaitOnMainWaitEvent;
            ShutdownMonitoring::ServerShutdownSynchronization::AddComponent(main);
        }

        std::string ApplyOutputLocaleOverride()
        {
            std::string localeTag{ Settings::User().Get<Settings::Setting::OutputLocale>() };

            if (localeTag.empty())
            {
                return {};
            }

            if (!AppInstaller::Resource::SetLanguageOverride(localeTag))
            {
                AICLI_LOG(CLI, Warning, << "Failed to apply output locale override from settings: " << localeTag);
                return {};
            }

            return localeTag;
        }
    }

    void Invocation::Log(const Execution::Args& args, std::wstring_view commandLine) const
    {
        if (!Logging::Log().IsEnabled(Logging::Channel::Core, Logging::Level::Info) &&
            !Logging::Log().IsEnabled(Logging::Channel::CLI, Logging::Level::Info))
        {
            return;
        }

        const auto parsedArgsForLog = CompleteCommand::GetArgumentsForLog(args);
        std::vector<std::string_view> proxies;
        if (const auto* parsedProxies = parsedArgsForLog.GetArgs(Execution::Args::Type::Proxy))
        {
            proxies.assign(parsedProxies->begin(), parsedProxies->end());
        }
        if (Settings::StringToStringAdminSetting(parsedArgsForLog.GetArg(Execution::Args::Type::SettingName)) ==
            Settings::StringAdminSetting::DefaultProxy)
        {
            if (const auto* settingValues = parsedArgsForLog.GetArgs(Execution::Args::Type::SettingValue))
            {
                proxies.insert(proxies.end(), settingValues->begin(), settingValues->end());
            }
        }
        // Match longer values first so shorter proxies cannot alter them.
        std::sort(proxies.begin(), proxies.end(), [](std::string_view a, std::string_view b)
        {
            return a.size() == b.size() ? a > b : a.size() > b.size();
        });
        proxies.erase(std::unique(proxies.begin(), proxies.end()), proxies.end());

        AICLI_LOG(Core, Info, << "Command line Args: " << [&]() {
            auto commandLineForLog = Utility::ConvertToUTF8(commandLine);
            for (const auto proxy : proxies)
            {
                if (!proxy.empty())
                {
                    Utility::FindAndReplace(commandLineForLog, proxy, Settings::GetProxyUriForLog(proxy));
                }
            }
            return commandLineForLog;
        }());
        AICLI_LOG(CLI, Info, << "WinGet invoked with arguments:" << [&]() {
            auto argsForLog = m_args;
            for (const auto proxy : proxies)
            {
                if (!proxy.empty())
                {
                    const auto proxyForLog = Settings::GetProxyUriForLog(proxy);
                    for (auto& arg : argsForLog)
                    {
                        Utility::FindAndReplace(arg, proxy, proxyForLog);
                    }
                }
            }
            std::stringstream strstr;
            for (const auto& arg : argsForLog)
            {
                strstr << " '" << arg << '\'';
            }
            return strstr.str();
        }());
        Logging::Log().SetTag(Logging::Tag::HeadersComplete);
    }

    int CoreMain(int argc, wchar_t const** argv) try
    {
        // This prevents the OS package management from terminating the CLI process before it has had a chance to gracefully exit.
        RegisterShutdownBlocker();
        auto signalMainExit = wil::scope_exit([]() { GetMainWaitEvent().SetEvent(); });

        std::signal(SIGABRT, abort_signal_handler);

        init_apartment();
#ifndef AICLI_DISABLE_TEST_HOOKS
        // We have to do this here so the auto minidump config initialization gets caught
        Logging::OutputDebugStringLogger::Add();
        Logging::Log().SetEnabledChannels(Logging::Channel::All);
        Logging::Log().SetLevel(Logging::Level::Verbose);

        if (Settings::User().Get<Settings::Setting::EnableSelfInitiatedMinidump>())
        {
            Debugging::EnableSelfInitiatedMinidump();
        }

        Logging::OutputDebugStringLogger::Remove();
#endif

        Logging::UseGlobalTelemetryLoggerActivityIdOnly();

        Execution::Context context;
        auto previousThreadGlobals = context.SetForCurrentThread();

        // Set up debug string logging during initialization
        Logging::OutputDebugStringLogger::Add();
        Logging::Log().SetEnabledChannels(Logging::Channel::All);
        Logging::Log().SetLevel(Logging::Level::Verbose);

        Logging::Log().SetEnabledChannels(Settings::User().Get<Settings::Setting::LoggingChannelPreference>());
        Logging::Log().SetLevel(Settings::User().Get<Settings::Setting::LoggingLevelPreference>());
        Logging::FileLogger::Add();
        Logging::OutputDebugStringLogger::Remove();
        Logging::EnableWilFailureTelemetry();

        std::string outputLocaleOverride = ApplyOutputLocaleOverride();
        if (!outputLocaleOverride.empty())
        {
            AICLI_LOG(CLI, Info, << "Applied output locale override from settings: " << outputLocaleOverride);
        }

        // Set output to UTF8
        ConsoleOutputCPRestore utf8CP(CP_UTF8);

        Logging::Telemetry().SetCaller("winget-cli");
        // Defer the raw command-line log until proxy arguments have been parsed.
        Logging::Telemetry().LogStartup(false, false);

#ifndef AICLI_DISABLE_TEST_HOOKS
        if (!Settings::User().Get<Settings::Setting::KeepAllLogFiles>())
#endif
        {
            // Initiate the background cleanup of the log file location.
            Logging::FileLogger::BeginCleanup();
        }

        context.EnableSignalTerminationHandler();

        context << Workflow::ReportExecutionStage(Workflow::ExecutionStage::ParseArgs);

        // Convert incoming wide char args to UTF8
        std::vector<std::string> utf8Args;
        for (int i = 1; i < argc; ++i)
        {
            utf8Args.emplace_back(Utility::ConvertToUTF8(argv[i]));
        }

        Invocation invocation{ std::move(utf8Args) };

        // The root command is our fallback in the event of very bad or very little input
        std::unique_ptr<Command> command = std::make_unique<RootCommand>();
        auto wantsJson = [&]()
        {
            return context.Args.Contains(Execution::Args::Type::JsonOutput) && !context.Args.Contains(Execution::Args::Type::Help);
        };
        auto finish = [&](HRESULT result)
        {
            context.Reporter.CompleteJsonOutput(command->FullName(), result);
            return result;
        };

        try
        {
            auto logArguments = wil::scope_exit([&]() { invocation.Log(context.Args, GetCommandLineW()); });

            // Resolve the output format before reporting a policy block. Do not apply settings or execute commands.
            const bool enabled = Settings::GroupPolicies().IsEnabled(Settings::TogglePolicy::Policy::WinGetCommandLineInterfaces);
            try
            {
                while (auto subCommand = command->FindSubCommand(invocation))
                {
                    command = std::move(subCommand);
                }
                auto logCommand = wil::scope_exit([&]()
                    {
                        Logging::Telemetry().LogCommand(command->FullName(), wantsJson() ? JsonSchemaVersion : std::string_view{});
                    });
                command->ParseArguments(invocation, context.Args);
            }
            catch (...)
            {
                if (enabled)
                {
                    throw;
                }
            }

            if (!enabled)
            {
                AICLI_LOG(CLI, Error, << "WinGet is disabled by group policy");
                throw Settings::GroupPolicyException(Settings::TogglePolicy::Policy::WinGetCommandLineInterfaces);
            }

            context.UpdateForArgs();
            context.SetExecutingCommand(command.get());
            command->ValidateArguments(context.Args);
        }
        // Exceptions specific to parsing the arguments of a command
        catch (const CommandException& ce)
        {
            // Parsing can fail after --json but before UpdateForArgs selects the output channel.
            if (wantsJson())
            {
                context.Reporter.SetJsonOutput(context.Args);
                context.Reporter.Error() << ce.Message();
            }
            else
            {
                command->OutputHelp(context.Reporter, &ce);
            }
            AICLI_LOG(CLI, Error, << "Error encountered parsing command line: " << ce.Message());
            return finish(APPINSTALLER_CLI_ERROR_INVALID_CL_ARGUMENTS);
        }
        catch (const Settings::GroupPolicyException& e)
        {
            if (wantsJson())
            {
                context.Reporter.SetJsonOutput(context.Args);
            }
            // Report any action blocked by Group Policy.
            auto policy = Settings::TogglePolicy::GetPolicy(e.Policy());
            AICLI_LOG(CLI, Error, << "Operation blocked by Group Policy: " << policy.RegValueName());
            context.Reporter.Error() << Resource::String::DisabledByGroupPolicy(policy.PolicyName()) << std::endl;
            return finish(APPINSTALLER_CLI_ERROR_BLOCKED_BY_POLICY);
        }
        catch (...)
        {
            return finish(Workflow::HandleException(context, std::current_exception()));
        }

        return finish(Execute(context, command));
    }
    // End of the line exceptions that are not ever expected.
    // Telemetry cannot be reliable beyond this point, so don't let these happen.
    catch (...)
    {
        return APPINSTALLER_CLI_ERROR_INTERNAL_ERROR;
    }

    void ServerInitialize()
    {
#ifndef AICLI_DISABLE_TEST_HOOKS
        // We have to do this here so the auto minidump config initialization gets caught
        Logging::OutputDebugStringLogger::Add();
        Logging::Log().SetEnabledChannels(Logging::Channel::All);
        Logging::Log().SetLevel(Logging::Level::Verbose);

        if (Settings::User().Get<Settings::Setting::EnableSelfInitiatedMinidump>())
        {
            Debugging::EnableSelfInitiatedMinidump();
        }

        Logging::OutputDebugStringLogger::Remove();
#endif

        AppInstaller::CLI::Execution::COMContext::SetLoggers();
    }

    void InProcInitialize()
    {
#ifndef AICLI_DISABLE_TEST_HOOKS
        // We have to do this here so the auto minidump config initialization gets caught
        Logging::OutputDebugStringLogger::Add();
        Logging::Log().SetEnabledChannels(Logging::Channel::All);
        Logging::Log().SetLevel(Logging::Level::Verbose);

        if (Settings::User().Get<Settings::Setting::EnableSelfInitiatedMinidump>())
        {
            Debugging::EnableSelfInitiatedMinidump();
        }

        Logging::OutputDebugStringLogger::Remove();
#endif

        // Explicitly set default channel and level before user settings from PackageManagerSettings
        AppInstaller::CLI::Execution::COMContext::SetLoggers(AppInstaller::Logging::Channel::Defaults, AppInstaller::Logging::Level::Info);
    }
}
