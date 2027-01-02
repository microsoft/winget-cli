// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include <wininet.h>
#include <wil/resource.h>
#include <charconv>
#include "HttpFilter.h"
#include "Public/AppInstallerErrors.h"
#include "Public/AppInstallerLogging.h"
#include "Public/AppInstallerRuntime.h"
#include "Public/AppInstallerStrings.h"
#include "Public/winget/NetworkSettings.h"

using namespace std::string_view_literals;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Storage::Streams;
using namespace winrt::Windows::Web::Http;
using namespace winrt::Windows::Web::Http::Filters;
using namespace winrt::Windows::Web::Http::Headers;

namespace AppInstaller::Utility::HttpStream
{
    namespace
    {
        // HttpResponseMessage keeps the headers that describe the content separate from the others.
        bool IsContentHeader(std::wstring_view name)
        {
            std::wstring lowerName = Utility::ToLower(name);
            return lowerName.rfind(L"content-"sv, 0) == 0 ||
                lowerName == L"allow"sv ||
                lowerName == L"expires"sv ||
                lowerName == L"last-modified"sv;
        }

        std::wstring GetRawResponseHeaders(HINTERNET request)
        {
            DWORD sizeInBytes = 0;
            if (!HttpQueryInfoW(request, HTTP_QUERY_RAW_HEADERS_CRLF, nullptr, &sizeInBytes, nullptr))
            {
                THROW_LAST_ERROR_IF(GetLastError() != ERROR_INSUFFICIENT_BUFFER);
            }

            // The size includes the null terminator here, but not after a successful call.
            std::wstring result(sizeInBytes / sizeof(wchar_t) + 1, L'\0');
            sizeInBytes = static_cast<DWORD>(result.size() * sizeof(wchar_t));
            THROW_IF_WIN32_BOOL_FALSE(HttpQueryInfoW(request, HTTP_QUERY_RAW_HEADERS_CRLF, result.data(), &sizeInBytes, nullptr));
            result.resize(sizeInBytes / sizeof(wchar_t));

            return result;
        }

        void CopyResponseHeaders(HINTERNET request, const HttpResponseMessage& response)
        {
            std::wistringstream rawHeaders{ GetRawResponseHeaders(request) };
            std::wstring line;

            // The first line is the status
            std::getline(rawHeaders, line);

            while (std::getline(rawHeaders, line))
            {
                size_t separator = line.find(L':');
                if (separator == std::wstring::npos)
                {
                    continue;
                }

                std::wstring name = line.substr(0, separator);
                std::wstring value = line.substr(separator + 1);
                Utility::Trim(name);
                Utility::Trim(value);

                if (Utility::ToLower(name) == L"content-length"sv)
                {
                    response.Content().Headers().ContentLength(std::stoull(value));
                }
                else if (IsContentHeader(name))
                {
                    response.Content().Headers().TryAppendWithoutValidation(name, value);
                }
                else
                {
                    response.Headers().TryAppendWithoutValidation(name, value);
                }
            }
        }

        // Servers are allowed to ignore the Accept-Encoding of a request, so check what was actually sent.
        bool HasIdentityEncoding(const HttpResponseMessage& response)
        {
            auto headers = response.Content().Headers();
            if (!headers.HasKey(L"Content-Encoding"))
            {
                return true;
            }

            std::wstring encoding{ headers.Lookup(L"Content-Encoding") };
            Utility::Trim(encoding);
            return encoding.empty() || Utility::ToLower(encoding) == L"identity"sv;
        }

        // Gets the value of the Content-Length header, if it is present.
        std::optional<uint64_t> GetContentLength(HINTERNET request)
        {
            ULONGLONG contentLength = 0;
            DWORD contentLengthSize = sizeof(contentLength);
            if (!HttpQueryInfoW(
                request, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER64, &contentLength, &contentLengthSize, nullptr))
            {
                return std::nullopt;
            }

            return contentLength;
        }

        // The most that can be read from a response, and the error to use if there is more.
        struct SizeLimit
        {
            uint64_t Size = 0;
            HRESULT Error = E_UNEXPECTED;
        };

        // Stops reading once the body is larger than the limit, if there is one, so that it does not use excessive memory.
        IBuffer ReadResponseBody(HINTERNET request, const std::optional<SizeLimit>& limit)
        {
            DataWriter writer;
            std::vector<uint8_t> chunk(64 * 1024);
            DWORD bytesRead = 0;
            uint64_t totalRead = 0;

            do
            {
                THROW_IF_WIN32_BOOL_FALSE(InternetReadFile(request, chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead));
                totalRead += bytesRead;
                if (limit)
                {
                    THROW_HR_IF(limit->Error, totalRead > limit->Size);
                }
                writer.WriteBytes({ chunk.data(), chunk.data() + bytesRead });
            } while (bytesRead != 0);

            return writer.DetachBuffer();
        }

        // Parses a string that only consists of digits.
        std::optional<uint64_t> ParseNumber(std::string_view value)
        {
            uint64_t result = 0;
            auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
            if (error != std::errc{} || end != value.data() + value.size())
            {
                return std::nullopt;
            }

            return result;
        }

        // An inclusive range of bytes.
        struct ByteRange
        {
            uint64_t First = 0;
            uint64_t Last = 0;
        };

        // Parses a range in the format: a-b
        std::optional<ByteRange> ParseByteRange(std::string_view value)
        {
            size_t separator = value.find('-');
            if (separator == std::string_view::npos)
            {
                return std::nullopt;
            }

            auto first = ParseNumber(value.substr(0, separator));
            auto last = ParseNumber(value.substr(separator + 1));
            if (!first || !last || last.value() < first.value())
            {
                return std::nullopt;
            }

            return ByteRange{ first.value(), last.value() };
        }

        // Gets the range from the header of a request, if it has one.
        std::optional<ByteRange> GetRequestedRange(const HttpRequestMessage& request)
        {
            if (!request.Headers().HasKey(L"Range"))
            {
                return std::nullopt;
            }

            constexpr std::string_view prefix = "bytes="sv;
            std::string value = Utility::ConvertToUTF8(request.Headers().Lookup(L"Range"));

            // Without knowing what was requested, the response could not be checked.
            std::optional<ByteRange> result;
            if (value.rfind(prefix, 0) == 0)
            {
                result = ParseByteRange(std::string_view{ value }.substr(prefix.size()));
            }
            THROW_HR_IF(E_NOTIMPL, !result);

            return result;
        }

        // Gets the number of bytes that should be in the body of a partial response.
        // Throws if the response is not for exactly the requested range, as the caller would use the wrong bytes.
        // A server can only shorten a range that goes past the end of the file, which callers do not request.
        uint64_t ValidateContentRange(HINTERNET request, const ByteRange& requested)
        {
            constexpr HRESULT rangeError = HRESULT_FROM_WIN32(ERROR_NO_RANGES_PROCESSED);

            wchar_t header[128]{};
            DWORD headerSize = sizeof(header);
            THROW_HR_IF(rangeError, !HttpQueryInfoW(request, HTTP_QUERY_CONTENT_RANGE, header, &headerSize, nullptr));

            // format: bytes a-b/x where the unit is case-insensitive and x is either a number or *
            constexpr std::string_view prefix = "bytes "sv;
            std::string value = Utility::ToLower(Utility::ConvertToUTF8(header));
            Utility::Trim(value);
            size_t separator = value.find('/');
            THROW_HR_IF(rangeError, value.rfind(prefix, 0) != 0 || separator == std::string::npos);

            std::string_view view = value;
            auto actual = ParseByteRange(view.substr(prefix.size(), separator - prefix.size()));
            THROW_HR_IF(rangeError, !actual || actual->First != requested.First || actual->Last != requested.Last);

            std::string_view total = view.substr(separator + 1);
            if (total != "*"sv)
            {
                auto totalSize = ParseNumber(total);
                THROW_HR_IF(rangeError, !totalSize || actual->Last >= totalSize.value());
            }

            return actual->Last - actual->First + 1;
        }

        // The content of a response, which is not read from the connection until it is requested.
        // Only supports reading the entire body into a buffer, and only once.
        struct ProxyHttpContent : public winrt::implements<ProxyHttpContent, IHttpContent, IClosable>
        {
            ProxyHttpContent(const IHttpFilter& filter, wil::unique_hinternet&& connection, wil::unique_hinternet&& request, std::optional<uint64_t> rangeSize, std::optional<SizeLimit> limit) :
                m_filter(filter), m_connection(std::move(connection)), m_request(std::move(request)), m_rangeSize(rangeSize), m_limit(limit) {}

            HttpContentHeaderCollection Headers() const { return m_headers; }

            IAsyncOperationWithProgress<IBuffer, uint64_t> ReadAsBufferAsync()
            {
                auto strong_this{ get_strong() };

                // The WinINet calls are synchronous
                co_await winrt::resume_background();

                IBuffer body = ReadResponseBody(strong_this->m_request.get(), strong_this->m_limit);
                strong_this->ValidateSize(body.Length());
                co_return body;
            }

            bool TryComputeLength(uint64_t& length) const
            {
                length = 0;
                return false;
            }

            IAsyncOperationWithProgress<uint64_t, uint64_t> BufferAllAsync() { THROW_HR(E_NOTIMPL); }
            IAsyncOperationWithProgress<IInputStream, uint64_t> ReadAsInputStreamAsync() { THROW_HR(E_NOTIMPL); }
            IAsyncOperationWithProgress<winrt::hstring, uint64_t> ReadAsStringAsync() { THROW_HR(E_NOTIMPL); }
            IAsyncOperationWithProgress<uint64_t, uint64_t> WriteToStreamAsync(const IOutputStream&) { THROW_HR(E_NOTIMPL); }

            // The request is closed upon destruction, when it cannot be in use by a read.
            void Close() {}

        private:
            // A connection that is closed early can look like the end of the body, so check that all of it arrived.
            void ValidateSize(uint64_t size) const
            {
                std::optional<uint64_t> contentLength = GetContentLength(m_request.get());
                THROW_HR_IF(APPINSTALLER_CLI_ERROR_DOWNLOAD_SIZE_MISMATCH, contentLength && size != contentLength.value());

                // Content-Length is optional, but the size of a partial response is always known.
                THROW_HR_IF(APPINSTALLER_CLI_ERROR_DOWNLOAD_SIZE_MISMATCH, m_rangeSize && size != m_rangeSize.value());
            }

            // Keeps the session open. The handles must be closed in the reverse order of this declaration.
            IHttpFilter m_filter;
            wil::unique_hinternet m_connection;
            wil::unique_hinternet m_request;
            std::optional<uint64_t> m_rangeSize;
            std::optional<SizeLimit> m_limit;
            HttpContentHeaderCollection m_headers;
        };

        // Sends requests through a specific proxy using WinINet.
        // Only supports what is needed to read from a server; requests cannot have content.
        struct ProxyHttpFilter : public winrt::implements<ProxyHttpFilter, IHttpFilter, IClosable>
        {
            ProxyHttpFilter(const std::string& proxyUri, const HttpFilterOptions& options) : m_options(options)
            {
                AICLI_LOG(Core, Info, << "Using proxy " << Settings::GetProxyUriForLog(proxyUri));

                m_session.reset(InternetOpenW(
                    Utility::ConvertToUTF16(Runtime::GetDefaultUserAgent().get()).c_str(),
                    INTERNET_OPEN_TYPE_PROXY,
                    Utility::ConvertToUTF16(proxyUri).c_str(),
                    nullptr,
                    0));
                THROW_LAST_ERROR_IF_NULL_MSG(m_session, "InternetOpen() failed.");
            }

            IAsyncOperationWithProgress<HttpResponseMessage, HttpProgress> SendRequestAsync(HttpRequestMessage request)
            {
                auto strong_this{ get_strong() };

                // The WinINet calls are synchronous
                co_await winrt::resume_background();

                co_return strong_this->SendRequest(request);
            }

            // The session is closed upon destruction, when there cannot be any requests still using it.
            void Close() {}

        private:
            HttpResponseMessage SendRequest(const HttpRequestMessage& request)
            {
                THROW_HR_IF(E_NOTIMPL, static_cast<bool>(request.Content()));
                std::optional<ByteRange> requestedRange = GetRequestedRange(request);

                std::wstring url{ request.RequestUri().AbsoluteUri() };

                // Requesting only pointers into the URL avoids any changes to its escaping.
                URL_COMPONENTSW components{};
                components.dwStructSize = sizeof(components);
                components.dwHostNameLength = 1;
                components.dwUrlPathLength = 1;
                components.dwExtraInfoLength = 1;
                THROW_IF_WIN32_BOOL_FALSE(InternetCrackUrlW(url.c_str(), static_cast<DWORD>(url.size()), 0, &components));

                // The pointers can be null for components that are not in the URL.
                auto getComponent = [](const wchar_t* value, DWORD length) { return value ? std::wstring{ value, length } : std::wstring{}; };
                std::wstring host = getComponent(components.lpszHostName, components.dwHostNameLength);
                std::wstring path = getComponent(components.lpszUrlPath, components.dwUrlPathLength) +
                    getComponent(components.lpszExtraInfo, components.dwExtraInfoLength);
                path = path.substr(0, path.find(L'#'));

                wil::unique_hinternet connection{ InternetConnectW(
                    m_session.get(), host.c_str(), components.nPort, nullptr, nullptr, INTERNET_SERVICE_HTTP, 0, 0) };
                THROW_LAST_ERROR_IF_NULL_MSG(connection, "InternetConnect() failed.");

                DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION |
                    INTERNET_FLAG_NO_UI | INTERNET_FLAG_IGNORE_REDIRECT_TO_HTTPS;
                WI_SetFlagIf(flags, INTERNET_FLAG_SECURE, components.nScheme == INTERNET_SCHEME_HTTPS);

                wil::unique_hinternet httpRequest{ HttpOpenRequestW(
                    connection.get(), request.Method().Method().c_str(), path.c_str(), nullptr, nullptr, nullptr, flags, 0) };
                THROW_LAST_ERROR_IF_NULL_MSG(httpRequest, "HttpOpenRequest() failed.");

                for (const auto& header : request.Headers())
                {
                    std::wstring name{ header.Key() };
                    std::wstring lowerName = Utility::ToLower(name);

                    // WinINet manages the connection
                    if (lowerName == L"connection")
                    {
                        continue;
                    }

                    std::wstring headerLine = name + L": " + std::wstring{ header.Value() } + L"\r\n";
                    THROW_IF_WIN32_BOOL_FALSE(HttpAddRequestHeadersW(
                        httpRequest.get(), headerLine.c_str(), static_cast<DWORD>(headerLine.size()), HTTP_ADDREQ_FLAG_ADD | HTTP_ADDREQ_FLAG_REPLACE));
                }

                // The body is not decoded, and ranges must be offsets into the actual file.
                constexpr std::wstring_view acceptEncoding = L"Accept-Encoding: identity\r\n"sv;
                THROW_IF_WIN32_BOOL_FALSE(HttpAddRequestHeadersW(
                    httpRequest.get(), acceptEncoding.data(), static_cast<DWORD>(acceptEncoding.size()), HTTP_ADDREQ_FLAG_ADD | HTTP_ADDREQ_FLAG_REPLACE));

                THROW_LAST_ERROR_IF_MSG(!HttpSendRequestW(httpRequest.get(), nullptr, 0, nullptr, 0), "HttpSendRequest() failed.");

                DWORD status = 0;
                DWORD statusSize = sizeof(status);
                THROW_IF_WIN32_BOOL_FALSE(HttpQueryInfoW(
                    httpRequest.get(), HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &statusSize, nullptr));

                std::optional<uint64_t> rangeSize;
                std::optional<SizeLimit> limit;
                if (requestedRange && status == HTTP_STATUS_PARTIAL_CONTENT)
                {
                    rangeSize = ValidateContentRange(httpRequest.get(), requestedRange.value());
                    limit = SizeLimit{ rangeSize.value(), APPINSTALLER_CLI_ERROR_DOWNLOAD_SIZE_MISMATCH };
                }
                else if (requestedRange && status == HTTP_STATUS_OK && m_options.MaxFullResponseSize)
                {
                    // The server ignored the range and is sending the entire file
                    limit = SizeLimit{ m_options.MaxFullResponseSize.value(), HRESULT_FROM_WIN32(ERROR_NO_RANGES_PROCESSED) };
                    std::optional<uint64_t> contentLength = GetContentLength(httpRequest.get());
                    THROW_HR_IF(limit->Error, contentLength && contentLength.value() > limit->Size);
                }

                HttpResponseMessage response{ static_cast<HttpStatusCode>(status) };
                response.RequestMessage(request);
                // The caller may reject the response based on the status and headers, so leave reading the body to it.
                HINTERNET requestHandle = httpRequest.get();
                response.Content(winrt::make<ProxyHttpContent>(*this, std::move(connection), std::move(httpRequest), rangeSize, limit));
                CopyResponseHeaders(requestHandle, response);

                if (m_options.RequireIdentityEncoding && (status == HTTP_STATUS_OK || status == HTTP_STATUS_PARTIAL_CONTENT))
                {
                    THROW_HR_IF(WININET_E_DECODING_FAILED, !HasIdentityEncoding(response));
                }

                return response;
            }

            HttpFilterOptions m_options;
            wil::unique_hinternet m_session;
        };
    }

    IHttpFilter CreateHttpFilter(const HttpFilterOptions& options)
    {
        const auto& proxyUri = Settings::Network().GetProxyUri();
        if (proxyUri)
        {
            return winrt::make<ProxyHttpFilter>(proxyUri.value(), options);
        }

        // Disable the default caching behavior and use the Most Recent caching behavior instead
        // so we don't use a stale cached resource.
        HttpBaseProtocolFilter filter;
        filter.CacheControl().ReadBehavior(HttpCacheReadBehavior::MostRecent);
        return filter;
    }
}
