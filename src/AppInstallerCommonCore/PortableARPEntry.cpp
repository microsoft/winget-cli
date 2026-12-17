// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "winget/PortableARPEntry.h"
#include "winget/Manifest.h"
#include "AppInstallerLogging.h"
#include <functional>

using namespace AppInstaller::Utility;

#define VALUENAMECASE(valueName) case PortableValueName::valueName: return s_##valueName;

namespace AppInstaller::Registry::Portable
{
#ifndef AICLI_DISABLE_TEST_HOOKS
    using GetPortableARPRootFunc = std::function<HKEY(Manifest::ScopeEnum, REGSAM)>;
    static GetPortableARPRootFunc s_GetPortableARPRootOverride;

    void TestHook_SetPortableARPRoot_Override(GetPortableARPRootFunc value)
    {
        s_GetPortableARPRootOverride = std::move(value);
    }
#endif

    namespace
    {
        constexpr std::wstring_view s_UninstallRegistry = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
        constexpr std::wstring_view s_DisplayName = L"DisplayName";
        constexpr std::wstring_view s_DisplayVersion = L"DisplayVersion";
        constexpr std::wstring_view s_Publisher = L"Publisher";
        constexpr std::wstring_view s_InstallDate = L"InstallDate";
        constexpr std::wstring_view s_URLInfoAbout = L"URLInfoAbout";
        constexpr std::wstring_view s_HelpLink = L"HelpLink";
        constexpr std::wstring_view s_UninstallString = L"UninstallString";
        constexpr std::wstring_view s_WinGetInstallerType = L"WinGetInstallerType";
        constexpr std::wstring_view s_InstallLocation = L"InstallLocation";
        constexpr std::wstring_view s_PortableTargetFullPath = L"TargetFullPath";
        constexpr std::wstring_view s_PortableSymlinkFullPath = L"SymlinkFullPath";
        constexpr std::wstring_view s_SHA256 = L"SHA256";
        constexpr std::wstring_view s_WinGetPackageIdentifier = L"WinGetPackageIdentifier";
        constexpr std::wstring_view s_WinGetSourceIdentifier = L"WinGetSourceIdentifier";
        constexpr std::wstring_view s_InstallDirectoryCreated = L"InstallDirectoryCreated";
        constexpr std::wstring_view s_InstallDirectoryAddedToPath = L"InstallDirectoryAddedToPath";

        HKEY GetRoot(Manifest::ScopeEnum scope, REGSAM view)
        {
#ifndef AICLI_DISABLE_TEST_HOOKS
            if (s_GetPortableARPRootOverride)
            {
                return s_GetPortableARPRootOverride(scope, view);
            }
#else
            UNREFERENCED_PARAMETER(view);
#endif
            return scope == Manifest::ScopeEnum::Machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        }
    }

    PortableARPEntry::PortableARPEntry(Manifest::ScopeEnum scope, Utility::Architecture arch, const std::string& productCode)
    {
        m_scope = scope;
        m_arch = arch;
        m_productCode = productCode;

        if (m_scope == Manifest::ScopeEnum::Machine)
        {
            // A 64-bit package goes in the 64-bit view: ARPHelper reads that view as X64 or Arm64, and the 32-bit view as X86.
            if (m_arch == Utility::Architecture::X64 || m_arch == Utility::Architecture::Arm64)
            {
                m_samDesired = KEY_WOW64_64KEY;
            }
            else
            {
                m_samDesired = KEY_WOW64_32KEY;
            }
        }
        else
        {
            // HKCU uninstall registry share the x64 registry view.
            m_samDesired = KEY_WOW64_64KEY;
        }

        m_root = GetRoot(m_scope, m_samDesired);
        m_subKey = std::wstring{ s_UninstallRegistry } + L"\\" + ConvertToUTF16(m_productCode);
        m_key = Key::OpenIfExists(m_root, m_subKey, 0, KEY_ALL_ACCESS | m_samDesired);

        if (m_key == NULL && m_scope == Manifest::ScopeEnum::Machine && m_arch == Utility::Architecture::Arm64)
        {
            // Earlier versions put the entry of an Arm64 package in the 32-bit view, where it is read back as X86.
            m_key = Key::OpenIfExists(GetRoot(m_scope, KEY_WOW64_32KEY), m_subKey, 0, KEY_ALL_ACCESS | KEY_WOW64_32KEY);
            m_inLegacyView = m_key != NULL;
        }

        if (m_key != NULL)
        {
            m_exists = true;
        }
        else
        {
            m_exists = false;
            m_key = Key::Create(m_root, m_subKey, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS | m_samDesired);
        }
    }

    void PortableARPEntry::MoveFromLegacyView()
    {
        if (!m_inLegacyView)
        {
            return;
        }

        Key key = Key::Create(m_root, m_subKey, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS | m_samDesired);
        // Until the old entry is deleted, remove the copy on failure so that the next attempt starts again from the old entry.
        auto removeCopy = wil::scope_exit([&]()
            {
                LOG_IF_WIN32_ERROR(RegDeleteTreeW(key, nullptr));
                key = Key{};
                LOG_IF_WIN32_ERROR(RegDeleteKeyExW(m_root, m_subKey.c_str(), m_samDesired, 0));
            });
        THROW_IF_WIN32_ERROR(RegCopyTreeW(m_key, nullptr, key));
        THROW_HR_IF(E_UNEXPECTED, !Key::Delete(GetRoot(m_scope, KEY_WOW64_32KEY), m_subKey, KEY_WOW64_32KEY));
        removeCopy.release();

        m_key = std::move(key);
        m_inLegacyView = false;
        AICLI_LOG(Core, Info, << "Moved the portable ARP entry of " << m_productCode << " from the 32-bit to the 64-bit registry view");
    }

    std::wstring_view ToString(PortableValueName valueName)
    {
        switch (valueName)
        {
            VALUENAMECASE(DisplayName);
            VALUENAMECASE(DisplayVersion);
            VALUENAMECASE(Publisher);
            VALUENAMECASE(InstallDate);
            VALUENAMECASE(URLInfoAbout);
            VALUENAMECASE(HelpLink);
            VALUENAMECASE(UninstallString);
            VALUENAMECASE(WinGetInstallerType);
            VALUENAMECASE(InstallLocation);
            VALUENAMECASE(PortableTargetFullPath);
            VALUENAMECASE(PortableSymlinkFullPath);
            VALUENAMECASE(SHA256);
            VALUENAMECASE(WinGetPackageIdentifier);
            VALUENAMECASE(WinGetSourceIdentifier);
            VALUENAMECASE(InstallDirectoryCreated);
            VALUENAMECASE(InstallDirectoryAddedToPath);
            default: return {};
        }
    }

    std::optional<Value> PortableARPEntry::operator[](PortableValueName valueName) const
    {
        return m_key[std::wstring{ ToString(valueName) }];
    }

    void PortableARPEntry::SetValue(PortableValueName valueName, const std::wstring& value)
    {
        MoveFromLegacyView();
        m_key.SetValue(std::wstring{ ToString(valueName) }, value, REG_SZ);
    }

    void PortableARPEntry::SetValue(PortableValueName valueName, const std::string_view& value)
    {
        MoveFromLegacyView();
        m_key.SetValue(std::wstring{ ToString(valueName) }, ConvertToUTF16(value), REG_SZ);
    }

    void PortableARPEntry::SetValue(PortableValueName valueName, bool& value)
    {
        MoveFromLegacyView();
        m_key.SetValue(std::wstring{ ToString(valueName) }, value);
    }

    void PortableARPEntry::Delete()
    {
        if (m_inLegacyView)
        {
            Registry::Key::Delete(GetRoot(m_scope, KEY_WOW64_32KEY), m_subKey, KEY_WOW64_32KEY);
        }
        else
        {
            Registry::Key::Delete(m_root, m_subKey, m_samDesired);
        }
    }
}