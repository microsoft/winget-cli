// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include "TestSettings.h"

#include <SourceFactory.h>
#include <Microsoft/PreIndexed/PackageStore.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <AppInstallerTelemetry.h>
#include <AppInstallerRuntime.h>
#include <AppInstallerDownloader.h>
#include <winget/UserSettings.h>
#include <winget/ExperimentalFeature.h>
#include <winget/Filesystem.h>
#include <winget/IconExtraction.h>
#include <winget/Authentication.h>
#include <winget/HttpClientHelper.h>
#include <sfsclient/SFSClient.h>

#ifdef AICLI_DISABLE_TEST_HOOKS
static_assert(false, "Test hooks have been disabled");
#endif

namespace AppInstaller
{
    // Don't forget to clear the overrides after use!
    // A good way is to create a helper struct that cleans when destroyed

    namespace Runtime
    {
        void TestHook_SetPathOverride(PathName target, const std::filesystem::path& path);
        void TestHook_SetPathOverride(PathName target, const Filesystem::PathDetails& details);
        void TestHook_ClearPathOverrides();
        void TestHook_SetIsRunningWithNonDefaultFullToken_Override(bool* value);
        void TestHook_SetIsRunningAsInteractiveUser_Override(bool* value);
    }

    namespace Repository
    {
        void TestHook_SetSourceFactoryOverride(const std::string& type, std::function<std::unique_ptr<ISourceFactory>()>&& factory);
        void TestHook_ClearSourceFactoryOverrides();
        void TestHook_SetExtractIconFromArpEntryResult_Override(std::vector<AppInstaller::Repository::ExtractedIconInfo>* result);
    }

    namespace Repository::Microsoft
    {
        void TestHook_SetPinningIndex_Override(std::optional<std::filesystem::path>&& indexPath);

        using GetARPKeyFunc = std::function<Registry::Key(Manifest::ScopeEnum, Utility::Architecture)>;
        void SetGetARPKeyOverride(GetARPKeyFunc value);

        using GetFontRegistryRootFunc = std::function<Registry::Key(Manifest::ScopeEnum)>;
        void TestHook_SetGetFontRegistryRootFunc(GetFontRegistryRootFunc value);
    }

    namespace Repository::Microsoft::PreIndexed
    {
        void TestHook_SetSourcePackageTrustValidation_Override(bool* result);
        void TestHook_SetDeployedPackageStore_Override(std::function<std::unique_ptr<IPackageStore>(const SourceDetails&)>* value);
    }

    namespace Fonts
    {
        using GetFontRegistryHiveFunc = std::function<Registry::Key(Manifest::ScopeEnum)>;
        void TestHook_SetGetFontRegistryHive_Override(GetFontRegistryHiveFunc value);
        void TestHook_SetFontSessionChangesDisabled(bool value);
        void TestHook_SetPackageFontFilesReadCallback(std::function<void()> value);
        void TestHook_SetFontRegistrationsReadCallback(std::function<void()> value);
    }

    namespace Logging
    {
        void TestHook_SetTelemetryOverride(std::shared_ptr<TelemetryTraceLogger> ttl);
    }

    namespace Settings
    {
        void SetUserSettingsOverride(UserSettings* value);
        void SetExperimentalFeatureOverride(const std::map<ExperimentalFeature::Feature, bool>* override);
    }

    namespace Registry::Environment
    {
        void TestHook_SetPathVariable_Override(
            const Registry::Key& userKey, const Registry::Key& machineKey, std::function<void()> notifyChange);
    }

    namespace Registry::Portable
    {
        void TestHook_SetPortableARPEntryRoots_Override(HKEY userRoot, HKEY machineRoot);
    }

    namespace Filesystem
    {
        // Return nullopt to use the real symlink implementation.
        using CreateSymlinkCallback = std::function<std::optional<bool>(const std::filesystem::path&, const std::filesystem::path&)>;
        void TestHook_SetCreateSymlinkCallback_Override(CreateSymlinkCallback* callback);
        void TestHook_SetCreateHardlinkFailure_Override(bool fail);
        void TestHook_SetIsSameVolume_Override(bool* result);
    }

    namespace Archive
    {
        void TestHook_SetScanArchiveResult_Override(bool* status);
        void TestHook_SetScanArchiveCalled_Signal(bool* status);
    }

    namespace CLI::Execution
    {
        void TestHook_SetConsoleWidth_Override(std::optional<size_t>* value);

        using ReadConsoleFunction = std::function<BOOL(wchar_t*, DWORD, DWORD*)>;
        void TestHook_SetReadConsole_Override(ReadConsoleFunction* value);
    }

    namespace CLI::Workflow
    {
        void TestHook_SetEnableWindowsFeatureResult_Override(std::optional<DWORD>&& result);
        void TestHook_SetDoesWindowsFeatureExistResult_Override(std::optional<DWORD>&& result);
        void TestHook_SetExtractArchiveWithTarResult_Override(std::optional<DWORD>&& result);
    }

    namespace Reboot
    {
        void TestHook_SetInitiateRebootResult_Override(bool* status);
        void TestHook_SetRegisterForRestartResult_Override(bool* status);
    }

    namespace Authentication
    {
        void TestHook_SetAuthenticationResult_Override(Authentication::AuthenticationResult* authResult);
    }

    namespace MSStore::TestHooks
    {
        void SetDisplayCatalogHttpPipelineStage_Override(std::shared_ptr<web::http::http_pipeline_stage> value);

        void SetSfsClientAppContents_Override(std::function<std::vector<SFS::AppContent>(std::string_view)>* value);

        void SetLicensingHttpPipelineStage_Override(std::shared_ptr<web::http::http_pipeline_stage> value);

        void TestHook_SetProvisionAfterInstall(bool* value);
    }

    namespace Utility::TestHooks
    {
        void SetDownloadResult_Function_Override(std::function<DownloadResult(
            const std::string& url,
            const std::filesystem::path& dest,
            DownloadType type,
            IProgressCallback& progress,
            std::optional<DownloadInfo> info)>* value);

        void SetDODownloadResult_Function_Override(std::function<DownloadResult(
            const std::string& url,
            const std::filesystem::path& dest,
            IProgressCallback& progress,
            std::optional<DownloadInfo> info)>* value);

        std::string ApplyAuthenticatedRedirectPolicyForTest(
            std::string_view currentUrl,
            std::string_view location,
            std::vector<DownloadRequestHeader>& requestHeaders);
    }
}

namespace TestHook
{
    struct SetPathVariable_Override
    {
        SetPathVariable_Override(std::function<void()> notifyChange = []() {}) :
            m_root(TestCommon::RegCreateVolatileTestRoot()),
            m_userKey(AppInstaller::Registry::Key::Create(m_root.get(), L"User", REG_OPTION_VOLATILE)),
            m_machineKey(AppInstaller::Registry::Key::Create(m_root.get(), L"Machine", REG_OPTION_VOLATILE))
        {
            m_userKey.SetValue(L"Path", L"C:\\WinGetTestPath\\User;", REG_EXPAND_SZ);
            m_machineKey.SetValue(L"Path", L"C:\\WinGetTestPath\\Machine;", REG_EXPAND_SZ);
            AppInstaller::Registry::Environment::TestHook_SetPathVariable_Override(m_userKey, m_machineKey, std::move(notifyChange));
        }

        ~SetPathVariable_Override()
        {
            AppInstaller::Registry::Environment::TestHook_SetPathVariable_Override({}, {}, {});
        }

    private:
        wil::unique_hkey m_root;
        AppInstaller::Registry::Key m_userKey;
        AppInstaller::Registry::Key m_machineKey;
    };

    struct SetPortableARPEntryRoots_Override
    {
        SetPortableARPEntryRoots_Override() :
            m_root(TestCommon::RegCreateVolatileTestRoot()),
            m_userRoot(TestCommon::RegCreateVolatileSubKey(m_root.get(), L"User")),
            m_machineRoot(TestCommon::RegCreateVolatileSubKey(m_root.get(), L"Machine"))
        {
            AppInstaller::Registry::Portable::TestHook_SetPortableARPEntryRoots_Override(m_userRoot.get(), m_machineRoot.get());
        }

        ~SetPortableARPEntryRoots_Override()
        {
            AppInstaller::Registry::Portable::TestHook_SetPortableARPEntryRoots_Override(nullptr, nullptr);
        }

        HKEY GetRoot(AppInstaller::Manifest::ScopeEnum scope) const
        {
            return scope == AppInstaller::Manifest::ScopeEnum::Machine ? m_machineRoot.get() : m_userRoot.get();
        }

    private:
        wil::unique_hkey m_root;
        wil::unique_hkey m_userRoot;
        wil::unique_hkey m_machineRoot;
    };

    struct SetPortableTestEnvironment_Override
    {
        HKEY GetARPRegistryRoot(AppInstaller::Manifest::ScopeEnum scope) const
        {
            return m_arpOverride.GetRoot(scope);
        }

    private:
        SetPathVariable_Override m_pathOverride;
        SetPortableARPEntryRoots_Override m_arpOverride;
    };

    struct SetCreateHardlinkFailure_Override
    {
        SetCreateHardlinkFailure_Override()
        {
            AppInstaller::Filesystem::TestHook_SetCreateHardlinkFailure_Override(true);
        }

        ~SetCreateHardlinkFailure_Override()
        {
            AppInstaller::Filesystem::TestHook_SetCreateHardlinkFailure_Override(false);
        }
    };

    struct SetCreateSymlinkCallback_Override
    {
        SetCreateSymlinkCallback_Override(AppInstaller::Filesystem::CreateSymlinkCallback callback) : m_callback(std::move(callback))
        {
            AppInstaller::Filesystem::TestHook_SetCreateSymlinkCallback_Override(&m_callback);
        }

        ~SetCreateSymlinkCallback_Override()
        {
            AppInstaller::Filesystem::TestHook_SetCreateSymlinkCallback_Override(nullptr);
        }

    private:
        AppInstaller::Filesystem::CreateSymlinkCallback m_callback;
    };

    struct SetCreateSymlinkResult_Override
    {
        SetCreateSymlinkResult_Override(bool status) :
            m_override([status](const std::filesystem::path&, const std::filesystem::path&) -> std::optional<bool>
            {
                return status;
            })
        {
        }

    private:
        SetCreateSymlinkCallback_Override m_override;
    };

    struct SetScanArchiveResult_Override
    {
        SetScanArchiveResult_Override(bool status) : m_status(status)
        {
            AppInstaller::Archive::TestHook_SetScanArchiveResult_Override(&m_status);
        }

        ~SetScanArchiveResult_Override()
        {
            AppInstaller::Archive::TestHook_SetScanArchiveResult_Override(nullptr);
        }

    private:
        bool m_status;
    };

    struct SetScanArchiveCalled_Signal
    {
        SetScanArchiveCalled_Signal()
        {
            AppInstaller::Archive::TestHook_SetScanArchiveCalled_Signal(&m_status);
        }

        ~SetScanArchiveCalled_Signal()
        {
            AppInstaller::Archive::TestHook_SetScanArchiveCalled_Signal(nullptr);
        }

        bool WasCalled() const
        {
            return m_status;
        }

    private:
        bool m_status = false;
    };

    // Makes every source package validate as trusted, so that the pre-indexed stores can be driven
    // against packages built by the test rather than against signed test data.
    struct SetSourcePackageTrustValidation_Override
    {
        SetSourcePackageTrustValidation_Override(bool status = true) : m_status(status)
        {
            AppInstaller::Repository::Microsoft::PreIndexed::TestHook_SetSourcePackageTrustValidation_Override(&m_status);
        }

        ~SetSourcePackageTrustValidation_Override()
        {
            AppInstaller::Repository::Microsoft::PreIndexed::TestHook_SetSourcePackageTrustValidation_Override(nullptr);
        }

    private:
        bool m_status;
    };

    // Takes the place of the deployed package store.
    struct SetDeployedPackageStore_Override
    {
        using Factory = std::function<std::unique_ptr<AppInstaller::Repository::Microsoft::PreIndexed::IPackageStore>(const AppInstaller::Repository::SourceDetails&)>;

        SetDeployedPackageStore_Override(Factory factory) : m_factory(std::move(factory))
        {
            AppInstaller::Repository::Microsoft::PreIndexed::TestHook_SetDeployedPackageStore_Override(&m_factory);
        }

        ~SetDeployedPackageStore_Override()
        {
            AppInstaller::Repository::Microsoft::PreIndexed::TestHook_SetDeployedPackageStore_Override(nullptr);
        }

    private:
        Factory m_factory;
    };

    // Whether the process appears to be running for an interactively logged on user.
    struct SetIsRunningAsInteractiveUser_Override
    {
        SetIsRunningAsInteractiveUser_Override(bool value) : m_value(value)
        {
            AppInstaller::Runtime::TestHook_SetIsRunningAsInteractiveUser_Override(&m_value);
        }

        ~SetIsRunningAsInteractiveUser_Override()
        {
            AppInstaller::Runtime::TestHook_SetIsRunningAsInteractiveUser_Override(nullptr);
        }

        // The point of most of these tests is what happens when this changes, so it is settable
        // rather than requiring a new scope.
        void Set(bool value) { m_value = value; }

    private:
        bool m_value;
    };

    struct SetPinningIndex_Override
    {
        SetPinningIndex_Override(const std::filesystem::path& indexPath)
        {
            AppInstaller::Repository::Microsoft::TestHook_SetPinningIndex_Override(indexPath);
        }

        ~SetPinningIndex_Override()
        {
            AppInstaller::Repository::Microsoft::TestHook_SetPinningIndex_Override({});
        }
    };

    struct SetExtractIconFromArpEntryResult_Override
    {
        SetExtractIconFromArpEntryResult_Override(std::vector<AppInstaller::Repository::ExtractedIconInfo> extractedIcons) : m_extractedIcons(std::move(extractedIcons))
        {
            AppInstaller::Repository::TestHook_SetExtractIconFromArpEntryResult_Override(&m_extractedIcons);
        }

        ~SetExtractIconFromArpEntryResult_Override()
        {
            AppInstaller::Repository::TestHook_SetExtractIconFromArpEntryResult_Override(nullptr);
        }

    private:
        std::vector<AppInstaller::Repository::ExtractedIconInfo> m_extractedIcons;
    };

    struct SetEnableWindowsFeatureResult_Override
    {
        SetEnableWindowsFeatureResult_Override(DWORD result)
        {
            AppInstaller::CLI::Workflow::TestHook_SetEnableWindowsFeatureResult_Override(result);
        }

        ~SetEnableWindowsFeatureResult_Override()
        {
            AppInstaller::CLI::Workflow::TestHook_SetEnableWindowsFeatureResult_Override({});
        }
    };

    struct SetDoesWindowsFeatureExistResult_Override
    {
        SetDoesWindowsFeatureExistResult_Override(DWORD result)
        {
            AppInstaller::CLI::Workflow::TestHook_SetDoesWindowsFeatureExistResult_Override(result);
        }

        ~SetDoesWindowsFeatureExistResult_Override()
        {
            AppInstaller::CLI::Workflow::TestHook_SetDoesWindowsFeatureExistResult_Override({});
        }
    };

    struct SetExtractArchiveWithTarResult_Override
    {
        SetExtractArchiveWithTarResult_Override(DWORD result)
        {
            AppInstaller::CLI::Workflow::TestHook_SetExtractArchiveWithTarResult_Override(result);
        }

        ~SetExtractArchiveWithTarResult_Override()
        {
            AppInstaller::CLI::Workflow::TestHook_SetExtractArchiveWithTarResult_Override({});
        }
    };

    struct SetInitiateRebootResult_Override
    {
        SetInitiateRebootResult_Override(bool status) : m_status(status)
        {
            AppInstaller::Reboot::TestHook_SetInitiateRebootResult_Override(&m_status);
        }

        ~SetInitiateRebootResult_Override()
        {
            AppInstaller::Reboot::TestHook_SetInitiateRebootResult_Override(nullptr);
        }

    private:
        bool m_status;
    };

    struct SetGetARPKey_Override
    {
        SetGetARPKey_Override(std::function<AppInstaller::Registry::Key(AppInstaller::Manifest::ScopeEnum, AppInstaller::Utility::Architecture)> function)
        {
            AppInstaller::Repository::Microsoft::SetGetARPKeyOverride(function);
        }

        ~SetGetARPKey_Override()
        {
            AppInstaller::Repository::Microsoft::SetGetARPKeyOverride({});
        }

    private:
    };

    struct SetRegisterForRestartResult_Override
    {
        SetRegisterForRestartResult_Override(bool status) : m_status(status)
        {
            AppInstaller::Reboot::TestHook_SetRegisterForRestartResult_Override(&m_status);
        }

        ~SetRegisterForRestartResult_Override()
        {
            AppInstaller::Reboot::TestHook_SetRegisterForRestartResult_Override(nullptr);
        }

    private:
        bool m_status;
    };

    struct SetAuthenticationResult_Override
    {
        SetAuthenticationResult_Override(AppInstaller::Authentication::AuthenticationResult authResult) : m_authResult(authResult)
        {
            AppInstaller::Authentication::TestHook_SetAuthenticationResult_Override(&m_authResult);
        }

        ~SetAuthenticationResult_Override()
        {
            AppInstaller::Authentication::TestHook_SetAuthenticationResult_Override(nullptr);
        }

    private:
        AppInstaller::Authentication::AuthenticationResult m_authResult;
    };

    struct SetDisplayCatalogHttpPipelineStage_Override
    {
        SetDisplayCatalogHttpPipelineStage_Override(std::shared_ptr<web::http::http_pipeline_stage> value)
        {
            AppInstaller::MSStore::TestHooks::SetDisplayCatalogHttpPipelineStage_Override(value);
        }

        ~SetDisplayCatalogHttpPipelineStage_Override()
        {
            AppInstaller::MSStore::TestHooks::SetDisplayCatalogHttpPipelineStage_Override(nullptr);
        }
    };

    struct SetSfsClientAppContents_Override
    {
        SetSfsClientAppContents_Override(std::function<std::vector<SFS::AppContent>(std::string_view)> value) : m_appContentsFunction(std::move(value))
        {
            AppInstaller::MSStore::TestHooks::SetSfsClientAppContents_Override(&m_appContentsFunction);
        }

        ~SetSfsClientAppContents_Override()
        {
            AppInstaller::MSStore::TestHooks::SetSfsClientAppContents_Override(nullptr);
        }

    private:
        std::function<std::vector<SFS::AppContent>(std::string_view)> m_appContentsFunction;
    };

    struct SetLicensingHttpPipelineStage_Override
    {
        SetLicensingHttpPipelineStage_Override(std::shared_ptr<web::http::http_pipeline_stage> value)
        {
            AppInstaller::MSStore::TestHooks::SetLicensingHttpPipelineStage_Override(value);
        }

        ~SetLicensingHttpPipelineStage_Override()
        {
            AppInstaller::MSStore::TestHooks::SetLicensingHttpPipelineStage_Override(nullptr);
        }
    };

    struct SetForceProvisionAfterInstall_Override
    {
        SetForceProvisionAfterInstall_Override(bool value) : m_value(value)
        {
            AppInstaller::MSStore::TestHooks::TestHook_SetProvisionAfterInstall(&m_value);
        }

        ~SetForceProvisionAfterInstall_Override()
        {
            AppInstaller::MSStore::TestHooks::TestHook_SetProvisionAfterInstall(nullptr);
        }

    private:
        bool m_value;
    };

    struct SetDownloadResult_Function_Override
    {
        SetDownloadResult_Function_Override(std::function<AppInstaller::Utility::DownloadResult(
            const std::string& url,
            const std::filesystem::path& dest,
            AppInstaller::Utility::DownloadType type,
            AppInstaller::IProgressCallback& progress,
            std::optional<AppInstaller::Utility::DownloadInfo> info)> value) : m_downloadFunction(std::move(value))
        {
            AppInstaller::Utility::TestHooks::SetDownloadResult_Function_Override(&m_downloadFunction);
        }

        ~SetDownloadResult_Function_Override()
        {
            AppInstaller::Utility::TestHooks::SetDownloadResult_Function_Override(nullptr);
        }

    private:
        std::function<AppInstaller::Utility::DownloadResult(
            const std::string& url,
            const std::filesystem::path& dest,
            AppInstaller::Utility::DownloadType type,
            AppInstaller::IProgressCallback& progress,
            std::optional<AppInstaller::Utility::DownloadInfo> info)> m_downloadFunction;
    };

    struct SetDODownloadResult_Function_Override
    {
        SetDODownloadResult_Function_Override(std::function<AppInstaller::Utility::DownloadResult(
            const std::string& url,
            const std::filesystem::path& dest,
            AppInstaller::IProgressCallback& progress,
            std::optional<AppInstaller::Utility::DownloadInfo> info)> value) : m_downloadFunction(std::move(value))
        {
            AppInstaller::Utility::TestHooks::SetDODownloadResult_Function_Override(&m_downloadFunction);
        }

        ~SetDODownloadResult_Function_Override()
        {
            AppInstaller::Utility::TestHooks::SetDODownloadResult_Function_Override(nullptr);
        }

    private:
        std::function<AppInstaller::Utility::DownloadResult(
            const std::string& url,
            const std::filesystem::path& dest,
            AppInstaller::IProgressCallback& progress,
            std::optional<AppInstaller::Utility::DownloadInfo> info)> m_downloadFunction;
    };

    struct SetConsoleWidth_Override
    {
        // Pass std::nullopt to simulate no console (redirected output);
        // pass a size_t value to simulate a console of that width.
        SetConsoleWidth_Override(std::optional<size_t> width) : m_width(width)
        {
            AppInstaller::CLI::Execution::TestHook_SetConsoleWidth_Override(&m_width);
        }

        ~SetConsoleWidth_Override()
        {
            AppInstaller::CLI::Execution::TestHook_SetConsoleWidth_Override(nullptr);
        }

    private:
        std::optional<size_t> m_width;
    };

    struct SetReadConsole_Override
    {
        SetReadConsole_Override(AppInstaller::CLI::Execution::ReadConsoleFunction function) : m_function(std::move(function))
        {
            AppInstaller::CLI::Execution::TestHook_SetReadConsole_Override(&m_function);
        }

        ~SetReadConsole_Override()
        {
            AppInstaller::CLI::Execution::TestHook_SetReadConsole_Override(nullptr);
        }

    private:
        AppInstaller::CLI::Execution::ReadConsoleFunction m_function;
    };

    struct SetGetFontRegistryRoot_Override
    {
        SetGetFontRegistryRoot_Override(std::function<AppInstaller::Registry::Key(AppInstaller::Manifest::ScopeEnum)> function)
        {
            AppInstaller::Repository::Microsoft::TestHook_SetGetFontRegistryRootFunc(function);
        }

        ~SetGetFontRegistryRoot_Override()
        {
            AppInstaller::Repository::Microsoft::TestHook_SetGetFontRegistryRootFunc({});
        }

    private:
    };

    struct SetIsRunningWithNonDefaultFullToken_Override
    {
        SetIsRunningWithNonDefaultFullToken_Override(bool value) : m_value(value)
        {
            AppInstaller::Runtime::TestHook_SetIsRunningWithNonDefaultFullToken_Override(&m_value);
        }

        ~SetIsRunningWithNonDefaultFullToken_Override()
        {
            AppInstaller::Runtime::TestHook_SetIsRunningWithNonDefaultFullToken_Override(nullptr);
        }

    private:
        bool m_value;
    };

    struct SetUserSettings_Override
    {
        SetUserSettings_Override(AppInstaller::Settings::UserSettings& settings)
        {
            AppInstaller::Settings::SetUserSettingsOverride(&settings);
        }

        ~SetUserSettings_Override()
        {
            AppInstaller::Settings::SetUserSettingsOverride(nullptr);
        }
    };

    struct SetSingleExperimentalFeature_Override
    {
        // Forcing a feature off matters as much as forcing it on, so that a test of the behavior
        // behind a disabled feature does not depend on the settings of the machine running it.
        SetSingleExperimentalFeature_Override(AppInstaller::Settings::ExperimentalFeature::Feature feature, bool enabled = true)
        {
            m_overrides[feature] = enabled;
            AppInstaller::Settings::SetExperimentalFeatureOverride(&m_overrides);
        }

        ~SetSingleExperimentalFeature_Override()
        {
            AppInstaller::Settings::SetExperimentalFeatureOverride(nullptr);
        }

    private:
        std::map<AppInstaller::Settings::ExperimentalFeature::Feature, bool> m_overrides;
    };
}
