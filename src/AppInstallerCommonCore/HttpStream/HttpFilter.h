// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <winrt/Windows.Web.Http.Filters.h>
#include <cstdint>
#include <optional>

namespace AppInstaller::Utility::HttpStream
{
    // Restrictions on the responses that are accepted when using the configured proxy.
    struct HttpFilterOptions
    {
        // Reject successful responses with encoded content, as their sizes and offsets are not those of the actual file.
        bool RequireIdentityEncoding = false;

        // The largest body to read when the server ignores the requested range and responds with the entire file.
        std::optional<uint64_t> MaxFullResponseSize;
    };

    // Creates the filter to use when constructing a winrt HttpClient.
    // HttpClient can only use the system proxy on its own, so when a proxy has been configured for winget the
    // filter sends the requests with WinINet instead, the same as is done for downloads.
    // The filter never satisfies a request with stale cached data.
    winrt::Windows::Web::Http::Filters::IHttpFilter CreateHttpFilter(const HttpFilterOptions& options = {});
}
