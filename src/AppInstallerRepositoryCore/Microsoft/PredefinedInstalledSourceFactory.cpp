// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "Microsoft/ARPHelper.h"
#include "Microsoft/FontHelper.h"
#include "Microsoft/PredefinedInstalledSourceFactory.h"
#include "Microsoft/SQLiteIndex.h"
#include "Microsoft/SQLiteIndexSource.h"
#include <winget/ManifestInstaller.h>
#include <winget/COMStaticStorage.h>
#include <winget/Registry.h>
#include <AppInstallerArchitecture.h>
#include <winget/ExperimentalFeature.h>
#include <atomic>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace AppInstaller::Repository::Microsoft
{
    namespace
    {
        std::optional<std::string> GetCachedMSIXName(const Utility::NormalizedString& id, const Utility::Version& version, SQLiteIndex& cacheData)
        {
            SearchRequest searchRequest;
            searchRequest.Inclusions.emplace_back(PackageMatchField::Id, MatchType::Exact, id);

            SQLiteIndex::SearchResult searchResult = cacheData.Search(searchRequest);

            if (searchResult.Matches.empty())
            {
                return std::nullopt;
            }

            if (searchResult.Matches.size() != 1)
            {
                // This is very unexpected, but just log it and carry on
                AICLI_LOG(Repo, Warning, << "Found multiple (" << searchResult.Matches.size() << ") cache entries for: " << id);
                return std::nullopt;
            }

            auto versionKeys = cacheData.GetVersionKeysById(searchResult.Matches[0].first);
            const SQLiteIndex::VersionKey* versionKey = nullptr;

            for (const auto& key : versionKeys)
            {
                if (key.VersionAndChannel.GetVersion() == version)
                {
                    versionKey = &key;
                    break;
                }
            }

            if (!versionKey)
            {
                return std::nullopt;
            }

            return cacheData.GetPropertyByPrimaryId(versionKey->ManifestId, PackageVersionProperty::Name);
        }

        struct MSIXEntry
        {
            winrt::Windows::ApplicationModel::Package Package;
            Utility::NormalizedString Id;
            Utility::NormalizedString Version;
            std::optional<Utility::NormalizedString> Name;
            std::exception_ptr DisplayNameError;
        };

        bool CanReadDisplayNamesOnWorkerThreads()
        {
            wil::unique_handle token;
            if (OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, token.put()) || GetLastError() != ERROR_NO_TOKEN)
            {
                return false;
            }

            ULONG languageCount = 0;
            ULONG bufferSize = 0;
            return GetThreadPreferredUILanguages(MUI_LANGUAGE_NAME | MUI_THREAD_LANGUAGES, &languageCount, nullptr, &bufferSize) && languageCount == 0;
        }

#ifndef AICLI_DISABLE_TEST_HOOKS
        size_t* s_MSIXDisplayNameWorkerCount_Override = nullptr;
#endif

        void ReadMSIXDisplayNames(std::vector<MSIXEntry>& entries)
        {
            const size_t missingNames = std::count_if(entries.begin(), entries.end(), [](const auto& entry) { return !entry.Name; });
            if (missingNames == 0 || Runtime::IsRunningAsSystem())
            {
                return;
            }

            std::atomic<size_t> next{ 0 };
            auto readNames = [&]()
            {
                for (size_t i = next++; i < entries.size(); i = next++)
                {
                    auto& entry = entries[i];
                    if (entry.Name)
                    {
                        continue;
                    }

                    try
                    {
                        auto displayName = entry.Package.DisplayName();
                        if (!displayName.empty())
                        {
                            entry.Name = Utility::ConvertToUTF8(displayName);
                        }
                    }
                    catch (...)
                    {
                        entry.DisplayNameError = std::current_exception();
                    }
                }
            };

            constexpr size_t MaxConcurrency = 4;
            std::vector<std::thread> workers;
            auto joinWorkers = wil::scope_exit([&]()
            {
                for (auto& worker : workers)
                {
                    worker.join();
                }
            });

            if (missingNames > 1 && CanReadDisplayNamesOnWorkerThreads())
            {
                try
                {
                    for (size_t i = 1; i < std::min(MaxConcurrency, missingNames); ++i)
                    {
                        workers.emplace_back([&]()
                        {
                            if (SUCCEEDED(LOG_IF_FAILED(RoInitialize(RO_INIT_MULTITHREADED))))
                            {
                                readNames();
                                RoUninitialize();
                            }
                        });
                    }
                }
                catch (const std::system_error& error)
                {
                    AICLI_LOG(Repo, Warning, << "Failed to start MSIX display name worker: " << error.what());
                }
            }

#ifndef AICLI_DISABLE_TEST_HOOKS
            if (s_MSIXDisplayNameWorkerCount_Override)
            {
                *s_MSIXDisplayNameWorkerCount_Override = workers.size();
            }
#endif
            readNames();
        }

        // Populates the index with the entries from MSIX.
        void PopulateIndexFromMSIX(SQLiteIndex& index, Manifest::ScopeEnum scope, SQLiteIndex* cacheData = nullptr)
        {
            using namespace winrt::Windows::ApplicationModel;
            using namespace winrt::Windows::Management::Deployment;
            using namespace winrt::Windows::Foundation::Collections;

            AICLI_LOG(Repo, Verbose, << "Examining MSIX entries for " << ScopeToString(scope));

            IIterable<Package> packages;
            PackageManager packageManager;

            if (scope == Manifest::ScopeEnum::Machine)
            {
                // May not be present on our oldest supported systems; simply ignore for the time being.
                IPackageManager9 packageManager9 = packageManager.try_as<IPackageManager9>();
                if (packageManager9)
                {
                    try
                    {
                        packages = packageManager.FindProvisionedPackages();
                    }
                    catch (const winrt::hresult_error& hre)
                    {
                        // Historically this API has not been accessible unelevated; if it fails, try to carry on
                        AICLI_LOG(Repo, Warning, << "FindProvisionedPackages failed, bypassing provisioned packages: 0x" << Logging::SetHRFormat << hre.code());
                    }
                }
                else
                {
                    AICLI_LOG(Repo, Warning, << "FindProvisionedPackages is not available on this version of Windows");
                }
            }
            else
            {
                // TODO: Consider if Optional packages should also be enumerated
                for (PackageTypes types : { PackageTypes::Main | PackageTypes::Framework, PackageTypes::Main, PackageTypes::Framework })
                {
                    try
                    {
                        packages = packageManager.FindPackagesForUserWithPackageTypes({}, types);
                        break;
                    }
                    catch (const winrt::hresult_error& hre)
                    {
                        if (hre.code() == E_NOT_SET)
                        {
                            // This OS issue occurs frequently enough that we will attempt to work around it by enumerating progressively fewer packages
                            AICLI_LOG(Repo, Warning, << "FindPackagesForUserWithPackageTypes returned E_NOT_SET for types: " << ToIntegral(types));
                        }
                        else
                        {
                            throw;
                        }
                    }
                }
            }

            // Failed to retrieve even an empty package list; make sure that these cases have a log to indicate why.
            if (!packages)
            {
                AICLI_LOG(Repo, Warning, << "MSIX package list not populated");
                return;
            }

            std::vector<MSIXEntry> entries;
            for (const auto& package : packages)
            {
                // System packages are part of the OS, and cannot be managed by the user.
                // Filter them out as there is no point in showing them in a package manager.
                auto signatureKind = package.SignatureKind();
                if (signatureKind == PackageSignatureKind::System)
                {
                    continue;
                }

                auto packageId = package.Id();
                auto packageVersion = packageId.Version();
                std::ostringstream version;
                version << packageVersion.Major << '.' << packageVersion.Minor << '.' << packageVersion.Build << '.' << packageVersion.Revision;

                MSIXEntry entry{ package, "MSIX\\" + Utility::ConvertToUTF8(packageId.FullName()), version.str() };
                if (cacheData)
                {
                    entry.Name = GetCachedMSIXName(entry.Id, entry.Version, *cacheData);
                }
                entries.emplace_back(std::move(entry));
            }

            ReadMSIXDisplayNames(entries);

            Manifest::Manifest manifest;
            manifest.Installers.emplace_back();
            manifest.DefaultLocalization.Add<Manifest::Localization::Tags>({ "msix" });

            for (const auto& entry : entries)
            {
                const auto& package = entry.Package;
                auto packageId = package.Id();
                manifest.Id = entry.Id;
                manifest.Version = entry.Version;

                if (entry.DisplayNameError)
                {
                    try
                    {
                        std::rethrow_exception(entry.DisplayNameError);
                    }
                    catch (const winrt::hresult_error& hre)
                    {
                        AICLI_LOG(Repo, Warning, << "winrt::hresult_error[0x" << Logging::SetHRFormat << hre.code() << ": " <<
                            Utility::ConvertToUTF8(hre.message()) << "] exception thrown when getting DisplayName for " << entry.Id);
                    }
                    catch (...)
                    {
                        AICLI_LOG(Repo, Warning, << "Unknown exception thrown when getting DisplayName for " << entry.Id);
                    }
                }

                manifest.DefaultLocalization.Add<Manifest::Localization::PackageName>(entry.Name ? *entry.Name : Utility::NormalizedString{ Utility::ConvertToUTF8(packageId.Name()) });
                manifest.Installers[0].PackageFamilyName = Utility::ConvertToUTF8(packageId.FamilyName());

                // Use the full name as a unique key for the path
                auto manifestId = index.AddManifest(manifest);

                index.SetMetadataByManifestId(manifestId, PackageVersionMetadata::InstalledType,
                    Manifest::InstallerTypeToString(Manifest::InstallerTypeEnum::Msix));

                auto architecture = Utility::ConvertToArchitectureEnum(packageId.Architecture());
                if (architecture)
                {
                    index.SetMetadataByManifestId(manifestId, PackageVersionMetadata::InstalledArchitecture,
                        ToString(architecture.value()));
                }

                // May not be present on our oldest supported systems; simply ignore for the time being.
                IPackage8 package8 = package.try_as<IPackage8>();
                if (package8)
                {
                    index.SetMetadataByManifestId(manifestId, PackageVersionMetadata::InstalledLocation,
                        Utility::ConvertToUTF8(package8.InstalledPath()));
                }
                else
                {
                    AICLI_LOG(Repo, Warning, << "Windows::ApplicationModel::Package::InstalledPath is not available on this version of Windows");
                }
            }
        }

        SQLiteIndex CreateAndPopulateIndex(PredefinedInstalledSourceFactory::Filter filter)
        {
            AICLI_LOG(Repo, Verbose, << "Creating PredefinedInstalledSource with filter [" << PredefinedInstalledSourceFactory::FilterToString(filter) << ']');

            // Create an in memory index
            SQLiteIndex index = SQLiteIndex::CreateNew(SQLITE_MEMORY_DB_CONNECTION_TARGET, SQLite::Version::Latest(), SQLiteIndex::CreateOptions::SupportPathless);

            // Put installed packages into the index
            if (filter == PredefinedInstalledSourceFactory::Filter::None || filter == PredefinedInstalledSourceFactory::Filter::ARP ||
                filter == PredefinedInstalledSourceFactory::Filter::User || filter == PredefinedInstalledSourceFactory::Filter::Machine)
            {
                ARPHelper arpHelper;
                if (filter != PredefinedInstalledSourceFactory::Filter::User)
                {
                    arpHelper.PopulateIndexFromARP(index, Manifest::ScopeEnum::Machine);
                }
                if (filter != PredefinedInstalledSourceFactory::Filter::Machine)
                {
                    arpHelper.PopulateIndexFromARP(index, Manifest::ScopeEnum::User);
                }
            }

            if (filter == PredefinedInstalledSourceFactory::Filter::None ||
                filter == PredefinedInstalledSourceFactory::Filter::MSIX ||
                filter == PredefinedInstalledSourceFactory::Filter::User)
            {
                PopulateIndexFromMSIX(index, Manifest::ScopeEnum::User);
            }
            else if (filter == PredefinedInstalledSourceFactory::Filter::Machine)
            {
                PopulateIndexFromMSIX(index, Manifest::ScopeEnum::Machine);
            }

            // Put Installed Fonts into the index.
            if (filter == PredefinedInstalledSourceFactory::Filter::None || filter == PredefinedInstalledSourceFactory::Filter::ARP ||
                filter == PredefinedInstalledSourceFactory::Filter::User || filter == PredefinedInstalledSourceFactory::Filter::Machine)
            {
                FontHelper fontHelper;
                if (filter != PredefinedInstalledSourceFactory::Filter::User)
                {
                    fontHelper.PopulateIndex(index, Manifest::ScopeEnum::Machine);
                }

                if (filter != PredefinedInstalledSourceFactory::Filter::Machine)
                {
                    fontHelper.PopulateIndex(index, Manifest::ScopeEnum::User);
                }
            }

            AICLI_LOG(Repo, Verbose, << " ... finished creating PredefinedInstalledSource");

            return index;
        }

        struct CachedInstalledIndex
        {
            struct Singleton : public WinRT::COMStaticStorageBase<CachedInstalledIndex>
            {
                Singleton() : COMStaticStorageBase(L"WindowsPackageManager.CachedInstalledIndex") {}
            };

            CachedInstalledIndex()
            {
                ARPHelper arpHelper;
                m_registryWatchers = arpHelper.CreateRegistryWatchers(Manifest::ScopeEnum::Unknown,
                    [this](Manifest::ScopeEnum, Utility::Architecture, wil::RegistryChangeKind) { ForceNextUpdate(); });

                FontHelper fontHelper;
                fontHelper.AddRegistryWatchers(Manifest::ScopeEnum::Unknown,
                    [this](Manifest::ScopeEnum, wil::RegistryChangeKind) { ForceNextUpdate(); }, m_registryWatchers);

                m_catalog = winrt::Windows::ApplicationModel::PackageCatalog::OpenForCurrentUser();
                m_eventRevoker = m_catalog.PackageStatusChanged(winrt::auto_revoke, [this](auto...) { ForceNextUpdate(); });
            }

            void UpdateIndexIfNeeded()
            {
                auto sharedLock = m_lock.lock_shared();
                if (CheckForUpdate())
                {
                    // Upgrade to exclusive
                    sharedLock.reset();
                    auto exclusiveLock = m_lock.lock_exclusive();

                    if (CheckForUpdate())
                    {
                        // TODO: To support servicing, the initial implementation of update will simply leverage
                        //       some data from the existing index to speed up the MSIX populate function.
                        //       In a larger update, we may want to make it possible to actually update the cache directly.
                        //       We may even persist the cache to disk to speed things up further.

                        // Set the update indicator to false before we start reading so that an external change can
                        // reindicate a need to update in the middle. But in the event that we error here, set it back to true
                        // to prevent an error from blocking further attempts.
                        m_forceNextUpdate = false;
                        auto scopeExit = wil::scope_exit([&]() { m_forceNextUpdate = true; });

                        // Populate from ARP using standard mechanism.
                        SQLiteIndex update = CreateAndPopulateIndex(PredefinedInstalledSourceFactory::Filter::ARP);

                        // Populate from MSIX, using localization data from the existing index if applicable.
                        PopulateIndexFromMSIX(update, Manifest::ScopeEnum::User, m_index.get());

                        m_index = std::make_unique<SQLiteIndex>(std::move(update));
                        scopeExit.release();
                    }
                }
            }

            SQLiteIndex GetCopy()
            {
                auto lock = m_lock.lock_shared();
                THROW_HR_IF(E_POINTER, !m_index);
                return SQLiteIndex::CopyFrom(SQLITE_MEMORY_DB_CONNECTION_TARGET, *m_index);
            }

            void ForceNextUpdate()
            {
                m_forceNextUpdate = true;
            }

        private:
            bool CheckForUpdate()
            {
                return (!m_index || m_forceNextUpdate.load());
            }

            wil::srwlock m_lock;
            std::atomic_bool m_forceNextUpdate{ false };
            std::unique_ptr<SQLiteIndex> m_index;
            std::vector<wil::unique_registry_watcher> m_registryWatchers;
            winrt::Windows::ApplicationModel::PackageCatalog m_catalog = nullptr;
            decltype(winrt::Windows::ApplicationModel::PackageCatalog{ nullptr }.PackageStatusChanged(winrt::auto_revoke, nullptr)) m_eventRevoker;
        };

        struct PredefinedInstalledSourceReference : public ISourceReference
        {
            PredefinedInstalledSourceReference(const SourceDetails& details) : m_details(details)
            {
                m_details.Identifier = "*PredefinedInstalledSource";

                if (PredefinedInstalledSourceFactory::StringToFilter(m_details.Arg) == PredefinedInstalledSourceFactory::Filter::NoneWithForcedCacheUpdate)
                {
                    GetCachedInstalledIndex()->ForceNextUpdate();
                }
            }

            std::string GetIdentifier() override { return m_details.Identifier; }

            SourceDetails& GetDetails() override { return m_details; };

            std::shared_ptr<ISource> Open(IProgressCallback& progress) override
            {
                // TODO: Maybe we do need to use it?
                UNREFERENCED_PARAMETER(progress);

                // Determine the filter
                PredefinedInstalledSourceFactory::Filter filter = PredefinedInstalledSourceFactory::StringToFilter(m_details.Arg);

                // Only cache for the unfiltered install data
                if (filter == PredefinedInstalledSourceFactory::Filter::None || filter == PredefinedInstalledSourceFactory::Filter::NoneWithForcedCacheUpdate)
                {
                    std::shared_ptr<CachedInstalledIndex> cachedIndex = GetCachedInstalledIndex();
                    cachedIndex->UpdateIndexIfNeeded();
                    return std::make_shared<SQLiteIndexSource>(m_details, cachedIndex->GetCopy(), true);
                }
                else
                {
                    return std::make_shared<SQLiteIndexSource>(m_details, CreateAndPopulateIndex(filter), true);
                }
            }

        private:
            std::shared_ptr<CachedInstalledIndex> GetCachedInstalledIndex()
            {
                static CachedInstalledIndex::Singleton s_installedIndex;
                return s_installedIndex.Get();
            }

            SourceDetails m_details;
        };

        // The factory for the predefined installed source.
        struct Factory : public ISourceFactory
        {
            std::string_view TypeName() const override final
            {
                return PredefinedInstalledSourceFactory::Type();
            }

            std::shared_ptr<ISourceReference> Create(const SourceDetails& details) override final
            {
                THROW_HR_IF(E_INVALIDARG, details.Type != PredefinedInstalledSourceFactory::Type());

                return std::make_shared<PredefinedInstalledSourceReference>(details);
            }

            bool Add(SourceDetails&, IProgressCallback&) override final
            {
                // Add should never be needed, as this is predefined.
                THROW_HR(E_NOTIMPL);
            }

            bool Update(const SourceDetails&, IProgressCallback&) override final
            {
                // Update could be used later, but not for now.
                THROW_HR(E_NOTIMPL);
            }

            bool Remove(const SourceDetails&, IProgressCallback&) override final
            {
                // Similar to add, remove should never be needed.
                THROW_HR(E_NOTIMPL);
            }
        };
    }

#ifndef AICLI_DISABLE_TEST_HOOKS
    void TestHook_SetMSIXDisplayNameWorkerCount_Override(size_t* value)
    {
        s_MSIXDisplayNameWorkerCount_Override = value;
    }
#endif

    std::string_view PredefinedInstalledSourceFactory::FilterToString(Filter filter)
    {
        switch (filter)
        {
        case AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory::Filter::None:
            return "None"sv;
        case AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory::Filter::ARP:
            return "ARP"sv;
        case AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory::Filter::MSIX:
            return "MSIX"sv;
        case AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory::Filter::User:
            return "User"sv;
        case AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory::Filter::Machine:
            return "Machine"sv;
        case AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory::Filter::NoneWithForcedCacheUpdate:
            return "NoneWithForcedCacheUpdate"sv;
        default:
            return "Unknown"sv;
        }
    }

    PredefinedInstalledSourceFactory::Filter PredefinedInstalledSourceFactory::StringToFilter(std::string_view filter)
    {
        if (filter == FilterToString(Filter::ARP))
        {
            return Filter::ARP;
        }
        else if (filter == FilterToString(Filter::MSIX))
        {
            return Filter::MSIX;
        }
        else if (filter == FilterToString(Filter::User))
        {
            return Filter::User;
        }
        else if (filter == FilterToString(Filter::Machine))
        {
            return Filter::Machine;
        }
        else if (filter == FilterToString(Filter::NoneWithForcedCacheUpdate))
        {
            return Filter::NoneWithForcedCacheUpdate;
        }
        else
        {
            return Filter::None;
        }
    }

    std::unique_ptr<ISourceFactory> PredefinedInstalledSourceFactory::Create()
    {
        return std::make_unique<Factory>();
    }
}
