// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <winrt/Windows.Web.Http.Filters.h>

namespace AppInstaller::Utility::HttpStream
{
    // Creates the filter to use when constructing a winrt HttpClient.
    // HttpClient can only use the system proxy on its own, so when a proxy has been configured for winget the
    // filter sends the requests with WinINet instead, the same as is done for downloads.
    // The filter never satisfies a request with stale cached data.
    winrt::Windows::Web::Http::Filters::IHttpFilter CreateHttpFilter();
}
