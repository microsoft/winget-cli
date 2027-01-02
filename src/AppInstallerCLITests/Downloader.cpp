// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "AppInstallerDownloader.h"
#include "HttpStream/HttpLocalCache.h"
#include "TestHooks.h"
#include "winget/Hash.h"
#include "winget/NetworkSettings.h"

#include <deliveryoptimizationerrors.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <wininet.h>
#include <winrt/Windows.Foundation.h>

#include <atomic>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>

using namespace AppInstaller;
using namespace AppInstaller::Utility;
using namespace std::chrono_literals;
using namespace std::string_literals;

namespace
{
    class LoopbackHttpServer
    {
    public:
        struct Request
        {
            std::string Path;
            std::string Headers;
            SOCKET Connection = INVALID_SOCKET;
        };

        explicit LoopbackHttpServer(std::function<std::string(const Request&)> responder)
            : m_responder(std::move(responder))
        {
            WSADATA data{};
            if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
            {
                throw std::runtime_error("WSAStartup failed");
            }

            m_listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (m_listener == INVALID_SOCKET)
            {
                WSACleanup();
                throw std::runtime_error("socket failed");
            }

            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            address.sin_port = 0;
            if (bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
                listen(m_listener, SOMAXCONN) == SOCKET_ERROR)
            {
                closesocket(m_listener);
                WSACleanup();
                throw std::runtime_error("loopback server bind/listen failed");
            }

            int addressLength = sizeof(address);
            if (getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &addressLength) == SOCKET_ERROR)
            {
                closesocket(m_listener);
                WSACleanup();
                throw std::runtime_error("getsockname failed");
            }

            m_port = ntohs(address.sin_port);
            m_worker = std::thread([this] { Run(); });
        }

        LoopbackHttpServer(const LoopbackHttpServer&) = delete;
        LoopbackHttpServer& operator=(const LoopbackHttpServer&) = delete;

        ~LoopbackHttpServer()
        {
            shutdown(m_listener, SD_BOTH);
            closesocket(m_listener);
            m_worker.join();
            for (auto& worker : m_connectionWorkers)
            {
                worker.join();
            }
            WSACleanup();
        }

        std::vector<Request> Requests() const
        {
            std::lock_guard lock(m_mutex);
            return m_requests;
        }

        std::string Url(std::string_view host, std::string_view path) const
        {
            return "http://" + std::string(host) + ":" + std::to_string(m_port) + std::string(path);
        }

        static void Send(const Request& request, std::string_view response)
        {
            size_t sent = 0;
            while (sent < response.size())
            {
                int written = send(request.Connection, response.data() + sent, static_cast<int>(response.size() - sent), 0);
                if (written <= 0)
                {
                    break;
                }
                sent += written;
            }
        }

    private:
        void Run()
        {
            while (true)
            {
                SOCKET connection = accept(m_listener, nullptr, nullptr);
                if (connection == INVALID_SOCKET)
                {
                    return;
                }

                m_connectionWorkers.emplace_back([this, connection] { Respond(connection); });
            }
        }

        void Respond(SOCKET connection)
        {
            auto closeConnection = wil::scope_exit([&]
                {
                    shutdown(connection, SD_BOTH);
                    closesocket(connection);
                });

            std::string requestText;
            char buffer[1024];
            while (requestText.find("\r\n\r\n") == std::string::npos)
            {
                int received = recv(connection, buffer, sizeof(buffer), 0);
                if (received <= 0)
                {
                    return;
                }
                requestText.append(buffer, received);
            }

            Request request;
            request.Connection = connection;
            auto requestLineEnd = requestText.find("\r\n");
            if (requestLineEnd != std::string::npos)
            {
                auto pathStart = requestText.find(' ');
                auto pathEnd = requestText.find(' ', pathStart + 1);
                if (pathStart != std::string::npos && pathEnd != std::string::npos)
                {
                    request.Path = requestText.substr(pathStart + 1, pathEnd - pathStart - 1);
                }
                request.Headers = requestText.substr(requestLineEnd + 2);
            }

            {
                std::lock_guard lock(m_mutex);
                m_requests.push_back(request);
            }

            Send(request, m_responder(request));
        }

        SOCKET m_listener = INVALID_SOCKET;
        uint16_t m_port = 0;
        std::function<std::string(const Request&)> m_responder;
        std::thread m_worker;
        std::vector<std::thread> m_connectionWorkers;
        mutable std::mutex m_mutex;
        std::vector<Request> m_requests;
    };

    struct SignalingProgressCallback : ProgressCallback
    {
        explicit SignalingProgressCallback(wil::unique_event& progressed) : m_progressed(progressed)
        {
        }

        void OnProgress(uint64_t, uint64_t, ProgressType) override
        {
            m_progressed.SetEvent();
        }

    private:
        wil::unique_event& m_progressed;
    };

    std::string RedirectResponse(int status, std::string_view location)
    {
        return "HTTP/1.1 " + std::to_string(status) + " Redirect\r\nLocation: " +
            std::string(location) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    }

    std::string SuccessResponse()
    {
        return "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n"
            "ok";
    }

    bool HasHeader(const LoopbackHttpServer::Request& request, std::string_view header)
    {
        std::string foldedHeaders = Utility::FoldCase(std::string_view{ request.Headers });
        std::string foldedHeader = Utility::FoldCase(header);
        return foldedHeaders.find(foldedHeader) != std::string::npos;
    }

    // Do not block forever if the other side stops reading but leaves the connection open.
    void SetSendTimeout(SOCKET connection)
    {
        DWORD timeout = 10000;
        setsockopt(connection, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    }

    // Sends 64 MB, which is more than any response should be allowed to use.
    // Returns false if the connection was closed before all of it was sent.
    bool SendLargeBody(const LoopbackHttpServer::Request& request)
    {
        SetSendTimeout(request.Connection);

        const std::string chunk(1024 * 1024, 'a');
        for (int i = 0; i < 64; ++i)
        {
            if (send(request.Connection, chunk.data(), static_cast<int>(chunk.size()), 0) <= 0)
            {
                return false;
            }
        }

        return true;
    }

    // Gets the result of opening a stream, which reports errors with different types of exceptions.
    HRESULT GetOpenStreamResult(const std::string& url)
    {
        try
        {
            GetReadOnlyStreamFromURI(url);
            return S_OK;
        }
        catch (...)
        {
            return winrt::to_hresult();
        }
    }

    // Responds to a CONNECT request by relaying data to and from the host until either side closes or stop is set.
    void RunTunnel(const LoopbackHttpServer::Request& request, const char* host, const std::atomic<bool>& stop)
    {
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* addresses = nullptr;
        if (getaddrinfo(host, "443", &hints, &addresses) != 0)
        {
            return;
        }
        auto freeAddresses = wil::scope_exit([&] { freeaddrinfo(addresses); });

        SOCKET server = INVALID_SOCKET;
        auto closeServer = wil::scope_exit([&]
            {
                if (server != INVALID_SOCKET)
                {
                    closesocket(server);
                }
            });

        for (auto address = addresses; address && server == INVALID_SOCKET; address = address->ai_next)
        {
            server = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
            if (server != INVALID_SOCKET && connect(server, address->ai_addr, static_cast<int>(address->ai_addrlen)) == SOCKET_ERROR)
            {
                closesocket(server);
                server = INVALID_SOCKET;
            }
        }

        if (server == INVALID_SOCKET)
        {
            return;
        }

        SetSendTimeout(request.Connection);
        SetSendTimeout(server);
        LoopbackHttpServer::Send(request, "HTTP/1.1 200 Connection established\r\n\r\n");

        char buffer[16 * 1024];
        while (!stop)
        {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(request.Connection, &readable);
            FD_SET(server, &readable);
            timeval timeout{ 0, 100 * 1000 };

            int ready = select(0, &readable, nullptr, nullptr, &timeout);
            if (ready == SOCKET_ERROR)
            {
                return;
            }

            for (auto [from, to] : { std::pair{ request.Connection, server }, std::pair{ server, request.Connection } })
            {
                if (ready == 0 || !FD_ISSET(from, &readable))
                {
                    continue;
                }

                int received = recv(from, buffer, sizeof(buffer), 0);
                if (received <= 0)
                {
                    return;
                }

                for (int sent = 0; sent < received;)
                {
                    int written = send(to, buffer + sent, received - sent, 0);
                    if (written <= 0)
                    {
                        return;
                    }
                    sent += written;
                }
            }
        }
    }

    DownloadInfo CreateDummyAuthDownloadInfo()
    {
        DownloadInfo info;
        info.RequestHeaders = {
            { "Authorization", "Bearer dummy-test-token", true },
            { "x-test-auth", "dummy-sensitive-value", true },
            { "x-test-header", "retained", false },
        };
        return info;
    }

    std::string HttpsRedirectUrl(std::string_view target, int status = 302, std::string_view host = "localhost")
    {
        auto escapedTarget = winrt::Windows::Foundation::Uri::EscapeComponent(Utility::ConvertToUTF16(target));
        return "https://" + std::string(host) + ":5001/DownloadRedirect/" + std::to_string(status) +
            "?target=" + Utility::ConvertToUTF8(escapedTarget);
    }
}

TEST_CASE("DownloadValidFileAndVerifyHash", "[Downloader]")
{
    TestCommon::TempFile tempFile("downloader_test"s, ".test"s);
    INFO("Using temporary file named: " << tempFile.GetPath());

    // Todo: point to files from our repo when the repo goes public
    ProgressCallback callback;
    auto result = Download("https://raw.githubusercontent.com/microsoft/msix-packaging/master/LICENSE", tempFile.GetPath(), DownloadType::Manifest, callback);

    REQUIRE(!result.Sha256Hash.empty());
    auto resultHash = result.Sha256Hash;

    auto expectedHash = SHA256::ConvertToBytes("d2a45116709136462ee7a1c42f0e75f0efa258fe959b1504dc8ea4573451b759");
    REQUIRE(std::equal(
        expectedHash.begin(),
        expectedHash.end(),
        resultHash.begin()));

    uint64_t expectedFileSize = 1119;
    REQUIRE(result.SizeInBytes == expectedFileSize);
    REQUIRE(std::filesystem::file_size(tempFile.GetPath()) == expectedFileSize);

    REQUIRE(result.ContentType);
    REQUIRE(!result.ContentType.value().empty());

    // Verify motw content
    std::filesystem::path motwFile(tempFile);
    motwFile += ":Zone.Identifier:$data";
    std::ifstream motwStream(motwFile);
    std::stringstream motwContent;
    motwContent << motwStream.rdbuf();
    std::string motwContentStr = motwContent.str();
    REQUIRE(motwContentStr.find("ZoneId=3") != std::string::npos);
}

TEST_CASE("ApplyAndRemoveMotw", "[Downloader]")
{
    TestCommon::TempFile tempFile("motw_test"s, ".test"s);
    std::ofstream{ tempFile.GetPath() } << "test";

    std::filesystem::path motwFile(tempFile);
    motwFile += ":Zone.Identifier:$data";

    ApplyMotwIfApplicable(tempFile, URLZONE_INTERNET);
    REQUIRE(std::ifstream{ motwFile }.is_open());

    RemoveMotwIfApplicable(tempFile);
    REQUIRE_FALSE(std::ifstream{ motwFile }.is_open());
}

TEST_CASE("DownloadValidFileAndCancel", "[Downloader]")
{
    TestCommon::TempFile tempFile("downloader_test"s, ".test"s);
    INFO("Using temporary file named: " << tempFile.GetPath());

    ProgressCallback callback;

    DownloadResult waitResult;
    std::thread waitThread([&]
        {
            waitResult = Download("https://aka.ms/win32-x64-user-stable", tempFile.GetPath(), DownloadType::Installer, callback);
        });

    callback.Cancel();

    waitThread.join();

    REQUIRE(waitResult.Sha256Hash.empty());
}

TEST_CASE("DownloadInvalidUrl", "[Downloader]")
{
    TestCommon::TempFile tempFile("downloader_test"s, ".test"s);
    INFO("Using temporary file named: " << tempFile.GetPath());

    ProgressCallback callback;

    REQUIRE_THROWS(Download("blargle-flargle-fluff", tempFile.GetPath(), DownloadType::Installer, callback));
}

TEST_CASE("AuthenticatedDownloadRedirectPolicy", "[Downloader]")
{
    using AppInstaller::Utility::TestHooks::ApplyAuthenticatedRedirectPolicyForTest;

    SECTION("Same origin retains authentication headers and resolves relative locations")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        auto redirectUrl = ApplyAuthenticatedRedirectPolicyForTest(
            "https://example.test:443/path/file", "../next", headers);

        REQUIRE(redirectUrl == "https://example.test/next");
        REQUIRE(headers.size() == 3);
        REQUIRE(headers[0].IsAuth);
        REQUIRE(headers[1].IsAuth);
    }

    SECTION("Origin comparison normalizes case and default ports")
    {
        auto urls = GENERATE(
            std::make_pair("HTTP://EXAMPLE.TEST:80/file", "http://example.test/next"),
            std::make_pair("HTTPS://EXAMPLE.TEST:443/file", "https://example.test/next"));
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;

        REQUIRE(ApplyAuthenticatedRedirectPolicyForTest(urls.first, urls.second, headers) == urls.second);
        REQUIRE(headers.size() == 3);
    }

    SECTION("Cross-origin redirect strips only sensitive headers")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        auto redirectUrl = ApplyAuthenticatedRedirectPolicyForTest(
            "https://example.test/path/file", "https://other.test/next", headers);

        REQUIRE(redirectUrl == "https://other.test/next");
        REQUIRE(headers.size() == 1);
        REQUIRE(headers[0].Name == "x-test-header");
    }

    SECTION("Port changes are cross-origin")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        ApplyAuthenticatedRedirectPolicyForTest(
            "https://example.test:8443/file", "https://example.test:8444/next", headers);

        REQUIRE(headers.size() == 1);
        REQUIRE_FALSE(headers[0].IsAuth);
    }

    SECTION("HTTP-to-HTTPS is cross-origin")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        ApplyAuthenticatedRedirectPolicyForTest(
            "http://example.test/file", "https://example.test/next", headers);

        REQUIRE(headers.size() == 1);
        REQUIRE_FALSE(headers[0].IsAuth);
    }

    SECTION("HTTPS downgrade is rejected")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        REQUIRE_THROWS_HR(
            ApplyAuthenticatedRedirectPolicyForTest(
                "https://example.test/file", "http://example.test/next", headers),
            HRESULT_FROM_WIN32(ERROR_HTTP_REDIRECT_FAILED));
        REQUIRE(headers.size() == 3);
    }

    SECTION("Non-HTTP redirect targets are rejected")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        REQUIRE_THROWS_HR(
            ApplyAuthenticatedRedirectPolicyForTest(
                "https://example.test/file", "ftp://example.test/next", headers),
            E_INVALIDARG);
    }

    SECTION("Authentication remains stripped across later redirects")
    {
        auto headers = CreateDummyAuthDownloadInfo().RequestHeaders;
        auto firstRedirect = ApplyAuthenticatedRedirectPolicyForTest(
            "https://example.test/file", "https://other.test/next", headers);

        ApplyAuthenticatedRedirectPolicyForTest(firstRedirect, "https://example.test/final", headers);
        REQUIRE(headers.size() == 1);
        REQUIRE_FALSE(headers[0].IsAuth);
    }
}

TEST_CASE("AuthenticatedDownloadRedirectTransport", "[Downloader]")
{
    for (int status : { 301, 302, 303, 307, 308 })
    {
        DYNAMIC_SECTION("Same-origin " << status << " redirect retains authentication")
        {
            LoopbackHttpServer server([status](const auto& request)
                {
                    return request.Path == "/start" ? RedirectResponse(status, "/final") : SuccessResponse();
                });
            ProgressCallback callback;
            std::ostringstream content;

            DownloadToStream(server.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

            REQUIRE(content.str() == "ok");
            auto requests = server.Requests();
            REQUIRE(requests.size() == 2);
            REQUIRE(HasHeader(requests[0], "Authorization: Bearer dummy-test-token"));
            REQUIRE(HasHeader(requests[1], "Authorization: Bearer dummy-test-token"));
            REQUIRE(HasHeader(requests[1], "x-test-auth: dummy-sensitive-value"));
            REQUIRE(HasHeader(requests[1], "x-test-header: retained"));
        }
    }

    SECTION("Cross-port redirect strips only authentication headers")
    {
        LoopbackHttpServer destination([](const auto&) { return SuccessResponse(); });
        LoopbackHttpServer source([&](const auto&)
            {
                return RedirectResponse(302, destination.Url("127.0.0.1", "/final"));
            });
        ProgressCallback callback;
        std::ostringstream content;

        DownloadToStream(source.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

        REQUIRE(content.str() == "ok");
        REQUIRE(source.Requests().size() == 1);
        REQUIRE(destination.Requests().size() == 1);
        REQUIRE(HasHeader(source.Requests()[0], "Authorization: Bearer dummy-test-token"));
        auto destinationRequest = destination.Requests()[0];
        REQUIRE_FALSE(HasHeader(destinationRequest, "Authorization:"));
        REQUIRE_FALSE(HasHeader(destinationRequest, "x-test-auth:"));
        REQUIRE(HasHeader(destinationRequest, "x-test-header: retained"));
    }

    SECTION("Concurrent redirects release unread responses before following the next hop")
    {
        DWORD originalLimit = 0;
        DWORD size = sizeof(originalLimit);
        REQUIRE(InternetQueryOptionW(nullptr, INTERNET_OPTION_MAX_CONNS_PER_SERVER, &originalLimit, &size));
        auto restoreLimit = wil::scope_exit([&]
            {
                LOG_IF_WIN32_BOOL_FALSE(InternetSetOptionW(nullptr, INTERNET_OPTION_MAX_CONNS_PER_SERVER, &originalLimit, sizeof(originalLimit)));
            });
        DWORD limit = 2;
        REQUIRE(InternetSetOptionW(nullptr, INTERNET_OPTION_MAX_CONNS_PER_SERVER, &limit, sizeof(limit)));

        wil::unique_event bothStarted{ wil::EventOptions::ManualReset };
        wil::unique_event releaseResponses{ wil::EventOptions::ManualReset };
        std::atomic<int> redirects = 0;
        LoopbackHttpServer server([&](const auto& request)
            {
                if (request.Path == "/start")
                {
                    if (++redirects == 2)
                    {
                        bothStarted.SetEvent();
                    }
                    bothStarted.wait(10000);
                    LoopbackHttpServer::Send(request,
                        "HTTP/1.1 302 Redirect\r\nLocation: /final\r\nContent-Length: 1\r\n"
                        "Cache-Control: no-store\r\nConnection: keep-alive\r\n\r\n");
                    releaseResponses.wait(10000);
                    return "x"s;
                }
                return SuccessResponse();
            });
        auto download = [&](ProgressCallback& callback)
            {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                auto uninitialize = wil::scope_exit([] { winrt::uninit_apartment(); });
                std::ostringstream content;
                DownloadToStream(server.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());
                return content.str();
            };
        ProgressCallback firstCallback;
        ProgressCallback secondCallback;
        auto first = std::async(std::launch::async, download, std::ref(firstCallback));
        auto second = std::async(std::launch::async, download, std::ref(secondCallback));
        auto release = wil::scope_exit([&] { releaseResponses.SetEvent(); });
        bool started = bothStarted.wait(10000);
        bool firstCompleted = first.wait_for(2s) == std::future_status::ready;
        bool secondCompleted = second.wait_for(2s) == std::future_status::ready;
        if (!firstCompleted || !secondCompleted)
        {
            firstCallback.Cancel();
            secondCallback.Cancel();
        }
        releaseResponses.SetEvent();
        auto firstContent = first.get();
        auto secondContent = second.get();

        REQUIRE(started);
        REQUIRE(firstCompleted);
        REQUIRE(secondCompleted);
        REQUIRE(firstContent == "ok");
        REQUIRE(secondContent == "ok");
        auto requests = server.Requests();
        REQUIRE(requests.size() == 4);
        for (const auto& request : requests)
        {
            REQUIRE(HasHeader(request, "Authorization: Bearer dummy-test-token"));
        }
    }

    SECTION("Cross-host redirect strips authentication headers")
    {
        std::string responseLocation;
        LoopbackHttpServer server([&](const auto& request)
            {
                return request.Path == "/start" ? RedirectResponse(302, responseLocation) : SuccessResponse();
            });
        ProgressCallback callback;
        std::ostringstream content;

        responseLocation = server.Url("localhost", "/final");
        DownloadToStream(server.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

        REQUIRE(content.str() == "ok");
        auto requests = server.Requests();
        REQUIRE(requests.size() == 2);
        REQUIRE(HasHeader(requests[0], "Authorization: Bearer dummy-test-token"));
        REQUIRE_FALSE(HasHeader(requests[1], "Authorization:"));
        REQUIRE_FALSE(HasHeader(requests[1], "x-test-auth:"));
        REQUIRE(HasHeader(requests[1], "x-test-header: retained"));
    }

    SECTION("Cross-origin multi-hop redirect keeps authentication stripped")
    {
        std::string otherOriginUrl;
        LoopbackHttpServer origin([&](const auto& request)
            {
                return request.Path == "/start" ? RedirectResponse(302, otherOriginUrl) : SuccessResponse();
            });
        LoopbackHttpServer otherOrigin([&](const auto&)
            {
                return RedirectResponse(302, origin.Url("127.0.0.1", "/final"));
            });
        otherOriginUrl = otherOrigin.Url("127.0.0.1", "/next");
        ProgressCallback callback;
        std::ostringstream content;

        DownloadToStream(origin.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

        REQUIRE(content.str() == "ok");
        REQUIRE(otherOrigin.Requests().size() == 1);
        auto originRequests = origin.Requests();
        REQUIRE(originRequests.size() == 2);
        REQUIRE(HasHeader(originRequests[0], "Authorization: Bearer dummy-test-token"));
        REQUIRE_FALSE(HasHeader(otherOrigin.Requests()[0], "Authorization:"));
        REQUIRE_FALSE(HasHeader(originRequests[1], "Authorization:"));
        REQUIRE_FALSE(HasHeader(originRequests[1], "x-test-auth:"));
        REQUIRE(HasHeader(originRequests[1], "x-test-header: retained"));
    }

    SECTION("Redirect loops fail after the bounded redirect chain")
    {
        const bool authenticated = GENERATE(true, false);
        CAPTURE(authenticated);
        const auto info = authenticated ? CreateDummyAuthDownloadInfo() : DownloadInfo{};
        LoopbackHttpServer server([](const auto&) { return RedirectResponse(302, "/loop"); });
        ProgressCallback callback;
        std::ostringstream content;

        REQUIRE_THROWS_HR(
            DownloadToStream(server.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, info),
            HRESULT_FROM_WIN32(ERROR_HTTP_REDIRECT_FAILED));

        REQUIRE(server.Requests().size() == 11);
        REQUIRE(content.str().empty());
    }

    SECTION("Redirects without a location fail without retrying")
    {
        const bool authenticated = GENERATE(true, false);
        CAPTURE(authenticated);
        const auto info = authenticated ? CreateDummyAuthDownloadInfo() : DownloadInfo{};
        LoopbackHttpServer server([](const auto&)
            {
                return "HTTP/1.1 302 Redirect\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"s;
            });
        ProgressCallback callback;
        std::ostringstream content;

        REQUIRE_THROWS_HR(
            DownloadToStream(server.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, info),
            HRESULT_FROM_WIN32(ERROR_HTTP_REDIRECT_FAILED));

        REQUIRE(server.Requests().size() == 1);
        REQUIRE(content.str().empty());
    }

    for (int status : { 301, 302, 303, 307, 308 })
    {
        DYNAMIC_SECTION("Unauthenticated " << status << " redirects preserve ordinary headers across origins")
        {
            LoopbackHttpServer destination([](const auto&) { return SuccessResponse(); });
            LoopbackHttpServer source([&](const auto&)
                {
                    return RedirectResponse(status, destination.Url("127.0.0.1", "/final"));
                });
            ProgressCallback callback;
            std::ostringstream content;
            DownloadInfo info;
            info.RequestHeaders = { { "x-test-header", "retained", false } };

            DownloadToStream(source.Url("127.0.0.1", "/start"), content, DownloadType::Installer, callback, info);

            REQUIRE(content.str() == "ok");
            REQUIRE(source.Requests().size() == 1);
            REQUIRE(destination.Requests().size() == 1);
            REQUIRE(HasHeader(destination.Requests()[0], "x-test-header: retained"));
        }
    }
}

TEST_CASE("AuthenticatedDownloadRedirectInstallerRouting", "[Downloader]")
{
    TestCommon::TestUserSettings settings;
    settings.Set<Settings::Setting::NetworkDownloader>(Settings::InstallerDownloader::DeliveryOptimization);
    auto originalProxy = Settings::Network().GetProxyUri();
    Settings::Network().SetProxyUri(std::nullopt);
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    TestCommon::TempFile tempFile("downloader_routing"s, ".test"s);
    ProgressCallback callback;
    bool doCalled = false;
    std::string expectedContent = "ok";

    SECTION("Authenticated installer downloads bypass DO and apply the redirect policy")
    {
        TestHook::SetDODownloadResult_Function_Override doOverride([&](const auto&, const auto&, auto&, auto) -> DownloadResult
            {
                doCalled = true;
                THROW_HR(E_FAIL);
            });
        LoopbackHttpServer destination([](const auto&) { return SuccessResponse(); });
        LoopbackHttpServer source([&](const auto&)
            {
                return RedirectResponse(302, destination.Url("127.0.0.1", "/final"));
            });

        Download(source.Url("127.0.0.1", "/start"), tempFile.GetPath(), DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

        REQUIRE_FALSE(doCalled);
        REQUIRE(source.Requests().size() == 1);
        REQUIRE(destination.Requests().size() == 1);
        REQUIRE(HasHeader(source.Requests()[0], "Authorization: Bearer dummy-test-token"));
        REQUIRE_FALSE(HasHeader(destination.Requests()[0], "Authorization:"));
        REQUIRE_FALSE(HasHeader(destination.Requests()[0], "x-test-auth:"));
        REQUIRE(HasHeader(destination.Requests()[0], "x-test-header: retained"));
    }

    for (bool stallBody : { false, true })
    {
        DYNAMIC_SECTION("WinINet installer cancellation while waiting for " << (stallBody ? "body data" : "headers"))
        {
            const bool authenticated = GENERATE(true, false);
            CAPTURE(authenticated);
            const auto info = authenticated ? CreateDummyAuthDownloadInfo() : DownloadInfo{};
            settings.Set<Settings::Setting::NetworkDownloader>(Settings::InstallerDownloader::WinInet);
            wil::unique_event requestReceived{ wil::EventOptions::ManualReset };
            wil::unique_event bodyStarted{ wil::EventOptions::ManualReset };
            wil::unique_event releaseResponse{ wil::EventOptions::ManualReset };
            SignalingProgressCallback asyncCallback(bodyStarted);
            TestHook::SetDODownloadResult_Function_Override doOverride([&](const auto&, const auto&, auto&, auto) -> DownloadResult
                {
                    doCalled = true;
                    THROW_HR(E_UNEXPECTED);
                });
            LoopbackHttpServer server([&](const auto& request)
                {
                    requestReceived.SetEvent();
                    if (stallBody)
                    {
                        constexpr size_t ChunkSize = 1024 * 1024;
                        LoopbackHttpServer::Send(request, "HTTP/1.1 200 OK\r\nContent-Length: " +
                            std::to_string(ChunkSize + 1) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" +
                            std::string(ChunkSize, 'a'));
                    }
                    releaseResponse.wait(10000);
                    return stallBody ? "b"s : SuccessResponse();
                });
            auto download = std::async(std::launch::async, [&]
                {
                    winrt::init_apartment(winrt::apartment_type::multi_threaded);
                    auto uninitialize = wil::scope_exit([] { winrt::uninit_apartment(); });
                    return Download(server.Url("127.0.0.1", "/start"), tempFile.GetPath(),
                        DownloadType::Installer, asyncCallback, info);
                });
            auto release = wil::scope_exit([&] { releaseResponse.SetEvent(); });
            bool started = (stallBody ? bodyStarted : requestReceived).wait(10000);
            if (stallBody)
            {
                std::this_thread::sleep_for(100ms);
            }
            asyncCallback.Cancel();
            bool cancelledBeforeRelease = download.wait_for(2s) == std::future_status::ready;
            releaseResponse.SetEvent();
            auto result = download.get();

            REQUIRE(started);
            REQUIRE(cancelledBeforeRelease);
            REQUIRE(result.Sha256Hash.empty());
            REQUIRE_FALSE(doCalled);
            return;
        }
    }

    SECTION("Already cancelled WinINet downloads do not send a request")
    {
        const bool authenticated = GENERATE(true, false);
        CAPTURE(authenticated);
        const auto info = authenticated ? CreateDummyAuthDownloadInfo() : DownloadInfo{};
        settings.Set<Settings::Setting::NetworkDownloader>(Settings::InstallerDownloader::WinInet);
        LoopbackHttpServer server([](const auto&) { return SuccessResponse(); });
        callback.Cancel();

        auto result = Download(server.Url("127.0.0.1", "/start"), tempFile.GetPath(),
            DownloadType::Installer, callback, info);

        REQUIRE(result.Sha256Hash.empty());
        REQUIRE(server.Requests().empty());
        return;
    }

    SECTION("Cancellation during a redirect does not request the next hop")
    {
        const bool authenticated = GENERATE(true, false);
        CAPTURE(authenticated);
        const auto info = authenticated ? CreateDummyAuthDownloadInfo() : DownloadInfo{};
        settings.Set<Settings::Setting::NetworkDownloader>(Settings::InstallerDownloader::WinInet);
        LoopbackHttpServer server([&](const auto& request)
            {
                if (request.Path == "/start")
                {
                    callback.Cancel();
                    return RedirectResponse(302, "/final");
                }
                return SuccessResponse();
            });

        auto result = Download(server.Url("127.0.0.1", "/start"), tempFile.GetPath(),
            DownloadType::Installer, callback, info);

        REQUIRE(result.Sha256Hash.empty());
        REQUIRE(server.Requests().size() == 1);
        return;
    }

    SECTION("Unauthenticated installer downloads still use DO")
    {
        expectedContent = "do";
        LoopbackHttpServer server([](const auto&) { return SuccessResponse(); });
        TestHook::SetDODownloadResult_Function_Override doOverride([&](const auto&, const auto& dest, auto&, auto info) -> DownloadResult
            {
                doCalled = true;
                REQUIRE(info);
                REQUIRE(info->RequestHeaders.size() == 1);
                REQUIRE(info->RequestHeaders[0].Name == "x-test-header");
                REQUIRE_FALSE(info->RequestHeaders[0].IsAuth);
                std::ofstream file(dest);
                file << "do";
                return {};
            });
        DownloadInfo info;
        info.RequestHeaders = { { "x-test-header", "retained", false } };

        Download(server.Url("127.0.0.1", "/start"), tempFile.GetPath(), DownloadType::Installer, callback, info);

        REQUIRE(doCalled);
        REQUIRE(server.Requests().empty());
    }

    SECTION("Unauthenticated DO failures still fall back and discard partial files")
    {
        TestHook::SetDODownloadResult_Function_Override doOverride([&](const auto&, const auto& dest, auto&, auto) -> DownloadResult
            {
                doCalled = true;
                std::ofstream file(dest);
                file << "partial";
                file.close();
                THROW_HR(E_FAIL);
            });
        LoopbackHttpServer server([](const auto& request)
            {
                return request.Path == "/start" ? RedirectResponse(302, "/final") : SuccessResponse();
            });
        DownloadInfo info;
        info.RequestHeaders = { { "x-test-header", "retained", false } };

        Download(server.Url("127.0.0.1", "/start"), tempFile.GetPath(), DownloadType::Installer, callback, info);

        REQUIRE(doCalled);
        REQUIRE(server.Requests().size() == 2);
        REQUIRE(HasHeader(server.Requests()[1], "x-test-header: retained"));
    }

    SECTION("Fatal DO policy errors do not fall back")
    {
        TestHook::SetDODownloadResult_Function_Override doOverride([&](const auto&, const auto&, auto&, auto) -> DownloadResult
            {
                doCalled = true;
                THROW_HR(DO_E_BLOCKED_BY_NO_NETWORK);
            });
        LoopbackHttpServer server([](const auto&) { return SuccessResponse(); });

        REQUIRE_THROWS_HR(
            Download(server.Url("127.0.0.1", "/start"), tempFile.GetPath(), DownloadType::Installer, callback),
            DO_E_BLOCKED_BY_NO_NETWORK);

        REQUIRE(doCalled);
        REQUIRE(server.Requests().empty());
        return;
    }

    std::ifstream file(tempFile.GetPath());
    std::ostringstream content;
    content << file.rdbuf();
    REQUIRE(content.str() == expectedContent);
}

// Requires LocalhostWebServer on port 5001 with a trusted certificate for localhost and 127.0.0.1.
TEST_CASE("AuthenticatedDownloadRedirectHttpsTransport", "[Downloader][.LocalhostWebServer]")
{
    const std::string headersUrl = "https://localhost:5001/DownloadHeaders";
    ProgressCallback callback;
    std::ostringstream content;

    for (int status : { 301, 302, 303, 307, 308 })
    {
        DYNAMIC_SECTION("Same-origin HTTPS " << status << " retains sensitive headers")
        {
            DownloadToStream(HttpsRedirectUrl(headersUrl, status), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

            REQUIRE(content.str() == "Authorization=True;x-test-auth=True;x-test-header=True");
        }

        DYNAMIC_SECTION("HTTPS-to-HTTP " << status << " is rejected before reaching the destination")
        {
            const bool authenticated = GENERATE(true, false);
            CAPTURE(authenticated);
            const auto info = authenticated ? CreateDummyAuthDownloadInfo() : DownloadInfo{};
            LoopbackHttpServer destination([](const auto&) { return SuccessResponse(); });

            REQUIRE_THROWS_HR(
                DownloadToStream(HttpsRedirectUrl(destination.Url("127.0.0.1", "/final"), status),
                    content, DownloadType::Installer, callback, info),
                HRESULT_FROM_WIN32(ERROR_HTTP_REDIRECT_FAILED));

            REQUIRE(destination.Requests().empty());
            REQUIRE(content.str().empty());
        }

        DYNAMIC_SECTION("Unauthenticated HTTPS " << status << " redirects preserve ordinary headers across origins")
        {
            DownloadInfo info;
            info.RequestHeaders = { { "x-test-header", "retained", false } };
            DownloadToStream(HttpsRedirectUrl("https://127.0.0.1:5001/DownloadHeaders", status),
                content, DownloadType::Installer, callback, info);

            REQUIRE(content.str() == "Authorization=False;x-test-auth=False;x-test-header=True");
        }
    }

    SECTION("Cross-host HTTPS strips sensitive headers")
    {
        DownloadToStream(HttpsRedirectUrl("https://127.0.0.1:5001/DownloadHeaders"),
            content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

        REQUIRE(content.str() == "Authorization=False;x-test-auth=False;x-test-header=True");
    }

    SECTION("Returning to the original HTTPS origin does not restore sensitive headers")
    {
        auto otherOriginRedirect = HttpsRedirectUrl(headersUrl, 302, "127.0.0.1");
        DownloadToStream(HttpsRedirectUrl(otherOriginRedirect), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo());

        REQUIRE(content.str() == "Authorization=False;x-test-auth=False;x-test-header=True");
    }

    SECTION("HTTPS downgrade remains blocked after sensitive headers have been stripped")
    {
        LoopbackHttpServer destination([](const auto&) { return SuccessResponse(); });
        auto otherOriginRedirect = HttpsRedirectUrl(destination.Url("127.0.0.1", "/final"), 302, "127.0.0.1");

        REQUIRE_THROWS_HR(
            DownloadToStream(HttpsRedirectUrl(otherOriginRedirect), content, DownloadType::Installer, callback, CreateDummyAuthDownloadInfo()),
            HRESULT_FROM_WIN32(ERROR_HTTP_REDIRECT_FAILED));

        REQUIRE(destination.Requests().empty());
        REQUIRE(content.str().empty());
    }
}

TEST_CASE("HttpStream_ReadLastFullPage", "[HttpStream]")
{
    Microsoft::WRL::ComPtr<IStream> stream;
    STATSTG stat = { 0 };

    for (size_t i = 0; i < 10; ++i)
    {
        stream = GetReadOnlyStreamFromURI("https://aka.ms/win32-x64-user-stable");

        stat = { 0 };
        REQUIRE(stream->Stat(&stat, STATFLAG_NONAME) == S_OK);

        if (stat.cbSize.QuadPart > 0)
        {
            break;
        }

        Sleep(500);
    }

    {
        INFO("https://aka.ms/win32-x64-user-stable gave back a 0 byte file");
        REQUIRE(stream);
    }

    LARGE_INTEGER seek;
    seek.QuadPart = (stat.cbSize.QuadPart / HttpStream::HttpLocalCache::PAGE_SIZE) * HttpStream::HttpLocalCache::PAGE_SIZE;
    REQUIRE(stream->Seek(seek, STREAM_SEEK_SET, nullptr) == S_OK);

    std::unique_ptr<BYTE[]> buffer = std::make_unique<BYTE[]>(HttpStream::HttpLocalCache::PAGE_SIZE);
    ULONG read = 0;
    REQUIRE(stream->Read(buffer.get(), static_cast<ULONG>(HttpStream::HttpLocalCache::PAGE_SIZE), &read) >= S_OK);
    REQUIRE(read == (stat.cbSize.QuadPart % HttpStream::HttpLocalCache::PAGE_SIZE));
}

TEST_CASE("GetHeaders_UsesConfiguredProxy", "[Downloader]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    // The host cannot be resolved, so the request can only succeed by going through the proxy.
    const std::string url = "http://winget-proxy-test.invalid/source2.msix?query=a%20b";

    SECTION("Success")
    {
        LoopbackHttpServer proxy([](const auto&)
            {
                return "HTTP/1.1 200 OK\r\nContent-Length: 1234\r\nx-ms-meta-sourceversion: 1.2.3.4\r\nConnection: close\r\n\r\n"s;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        auto headers = GetHeaders(url);

        REQUIRE(headers["x-ms-meta-sourceversion"] == "1.2.3.4");
        auto requests = proxy.Requests();
        REQUIRE(requests.size() == 1);
        // Proxied requests use the full URL, which may or may not include the default port.
        REQUIRE(requests[0].Path.find("http://winget-proxy-test.invalid") == 0);
        REQUIRE(requests[0].Path.find("/source2.msix?query=a%20b") != std::string::npos);
        REQUIRE(HasHeader(requests[0], "User-Agent: winget-cli"));
    }

    SECTION("Error status")
    {
        LoopbackHttpServer proxy([](const auto&)
            {
                return "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"s;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        REQUIRE_THROWS_HR(GetHeaders(url), MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 404));
    }
}

TEST_CASE("HttpStream_UsesConfiguredProxy", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    const std::string content = "0123456789";
    LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
        {
            // Only the initial HEAD request does not ask for a range
            if (!HasHeader(request, "Range: bytes="))
            {
                return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(content.size()) + "\r\nConnection: close\r\n\r\n";
            }

            return "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-9/10\r\nContent-Length: " +
                std::to_string(content.size()) + "\r\nConnection: close\r\n\r\n" + content;
        });
    Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

    // The host cannot be resolved, so the requests can only succeed by going through the proxy.
    auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");

    STATSTG stat{};
    REQUIRE(stream->Stat(&stat, STATFLAG_NONAME) == S_OK);
    REQUIRE(stat.cbSize.QuadPart == content.size());

    std::string buffer(content.size(), '\0');
    ULONG read = 0;
    REQUIRE(SUCCEEDED(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read)));
    REQUIRE(read == content.size());
    REQUIRE(buffer == content);

    // Any other encoding would change the size and offsets
    for (const auto& request : proxy.Requests())
    {
        REQUIRE(HasHeader(request, "Accept-Encoding: identity\r\n"));
    }
}

TEST_CASE("HttpStream_ProxyTruncatedResponse", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    // Without a Content-Length, only Content-Range indicates how much to expect
    std::string contentLength = GENERATE("Content-Length: 10\r\n"s, ""s);
    CAPTURE(contentLength);

    LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
        {
            if (!HasHeader(request, "Range: bytes="))
            {
                return "HTTP/1.1 200 OK\r\nContent-Length: 10\r\nConnection: close\r\n\r\n"s;
            }

            // Close the connection after sending only half of the content
            // The range unit is case-insensitive.
            return "HTTP/1.1 206 Partial Content\r\nContent-Range: Bytes 0-9/10\r\n" + contentLength + "Connection: close\r\n\r\n01234";
        });
    Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

    auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");

    std::string buffer(10, '\0');
    ULONG read = 0;
    REQUIRE(FAILED(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read)));
}

TEST_CASE("HttpStream_ProxyOversizedResponse", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    std::atomic<bool> sentEntireBody = false;

    {
        LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
            {
                if (!HasHeader(request, "Range: bytes="))
                {
                    return "HTTP/1.1 200 OK\r\nContent-Length: 10\r\nConnection: close\r\n\r\n"s;
                }

                // Without a Content-Length, the body continues until the connection is closed
                LoopbackHttpServer::Send(request, "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-9/10\r\nConnection: close\r\n\r\n");

                sentEntireBody = SendLargeBody(request);
                return ""s;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");

        std::string buffer(10, '\0');
        ULONG read = 0;
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == APPINSTALLER_CLI_ERROR_DOWNLOAD_SIZE_MISMATCH);
    }

    // The proxy has finished responding now that it is destroyed
    REQUIRE(!sentEntireBody);
}

TEST_CASE("HttpStream_ProxyRangeNotSupported", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    const std::string url = "http://winget-proxy-test.invalid/source2.msix";
    constexpr uint64_t cacheSize = static_cast<uint64_t>(HttpStream::HttpLocalCache::PAGE_SIZE) * HttpStream::HttpLocalCache::MAX_PAGES;

    SECTION("Fits in cache")
    {
        const std::string content = std::string(HttpStream::HttpLocalCache::PAGE_SIZE * 2, 'a') + "0123456789";
        LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
            {
                std::string response = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(content.size()) + "\r\nConnection: close\r\n\r\n";
                return HasHeader(request, "Range: bytes=") ? response + content : response;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI(url);

        // Reading the start gets the entire file, so the end can then be read without another request
        std::string buffer(10, '\0');
        ULONG read = 0;
        REQUIRE(SUCCEEDED(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read)));
        REQUIRE(buffer == "aaaaaaaaaa");

        LARGE_INTEGER seek{};
        seek.QuadPart = content.size() - buffer.size();
        REQUIRE(stream->Seek(seek, STREAM_SEEK_SET, nullptr) == S_OK);
        REQUIRE(SUCCEEDED(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read)));
        REQUIRE(read == buffer.size());
        REQUIRE(buffer == "0123456789");
        REQUIRE(proxy.Requests().size() == 2);
    }

    SECTION("Different size than before")
    {
        // Without a Content-Length, only the initial HEAD request indicates how much to expect
        const std::string content = GENERATE("01234"s, "0123456789abcde"s);
        CAPTURE(content);

        LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
            {
                return HasHeader(request, "Range: bytes=") ?
                    "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" + content :
                    "HTTP/1.1 200 OK\r\nContent-Length: 10\r\nConnection: close\r\n\r\n"s;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI(url);

        std::string buffer(10, '\0');
        ULONG read = 0;
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == APPINSTALLER_CLI_ERROR_DOWNLOAD_SIZE_MISMATCH);
    }

    SECTION("Content-Length is too large")
    {
        LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
            {
                // The body is truncated, so reading it before checking the size results in a different error
                std::string response = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(cacheSize + 1) + "\r\nConnection: close\r\n\r\n";
                return HasHeader(request, "Range: bytes=") ? response + "01234" : response;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI(url);

        std::string buffer(10, '\0');
        ULONG read = 0;
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == HRESULT_FROM_WIN32(ERROR_NO_RANGES_PROCESSED));
    }

    SECTION("Unknown size is too large")
    {
        std::atomic<bool> sentEntireBody = false;

        {
            LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
                {
                    // Leaving out the size causes it to be requested with a range
                    std::string response = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n";
                    if (!HasHeader(request, "Range: bytes="))
                    {
                        return response;
                    }

                    LoopbackHttpServer::Send(request, response);
                    sentEntireBody = SendLargeBody(request);
                    return ""s;
                });
            Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

            REQUIRE(GetOpenStreamResult(url) == HRESULT_FROM_WIN32(ERROR_NO_RANGES_PROCESSED));
        }

        // The proxy has finished responding now that it is destroyed
        REQUIRE(!sentEntireBody);
    }
}

TEST_CASE("HttpStream_ProxyContentEncoding", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    const std::string url = "http://winget-proxy-test.invalid/source2.msix";
    const std::string content = "0123456789";
    const std::string partialContent = "206 Partial Content\r\nContent-Range: bytes 0-9/10";
    const std::string identity = "Content-Encoding: Identity\r\n";
    const std::string gzip = "Content-Encoding: gzip\r\n";

    // The server uses the values from another thread, so they must be set before it starts.
    std::string headEncoding;
    std::string rangeEncoding;
    std::string rangeStatus;
    HRESULT expectedOpenResult = S_OK;
    HRESULT expectedReadResult = S_OK;
    std::tie(headEncoding, rangeStatus, rangeEncoding, expectedOpenResult, expectedReadResult) =
        GENERATE_COPY(table<std::string, std::string, std::string, HRESULT, HRESULT>({
            { "", partialContent, "", S_OK, S_OK },
            { identity, partialContent, identity, S_OK, S_OK },
            { gzip, partialContent, "", WININET_E_DECODING_FAILED, S_OK },
            { "", partialContent, gzip, S_OK, WININET_E_DECODING_FAILED },
            { "", "200 OK", gzip, S_OK, WININET_E_DECODING_FAILED },
        }));
    CAPTURE(headEncoding, rangeStatus, rangeEncoding);

    LoopbackHttpServer proxy([=](const LoopbackHttpServer::Request& request)
        {
            std::string commonHeaders = "Content-Length: " + std::to_string(content.size()) + "\r\nConnection: close\r\n\r\n";
            if (!HasHeader(request, "Range: bytes="))
            {
                return "HTTP/1.1 200 OK\r\n" + headEncoding + commonHeaders;
            }

            return "HTTP/1.1 " + rangeStatus + "\r\n" + rangeEncoding + commonHeaders + content;
        });
    Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

    // The encoding of the content does not affect the other headers
    REQUIRE_NOTHROW(GetHeaders(url));

    REQUIRE(GetOpenStreamResult(url) == expectedOpenResult);

    if (SUCCEEDED(expectedOpenResult))
    {
        auto stream = GetReadOnlyStreamFromURI(url);

        std::string buffer(content.size(), '\0');
        ULONG read = 0;
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == expectedReadResult);

        if (SUCCEEDED(expectedReadResult))
        {
            REQUIRE(buffer == content);
        }
    }
}

TEST_CASE("HttpStream_ProxyChecksHeadersBeforeBody", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    // The bodies are all truncated, so reading one before checking the headers results in a different error.
    SECTION("Service unavailable")
    {
        LoopbackHttpServer proxy([](const LoopbackHttpServer::Request& request)
            {
                // Leaving out the size causes it to be requested with a range
                if (!HasHeader(request, "Range: bytes="))
                {
                    return "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n"s;
                }

                return "HTTP/1.1 503 Service Unavailable\r\nRetry-After: 10\r\nContent-Length: 10\r\nConnection: close\r\n\r\n01234"s;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        REQUIRE_THROWS_HR(
            GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix"),
            APPINSTALLER_CLI_ERROR_SERVICE_UNAVAILABLE);
    }

    SECTION("Range ignored")
    {
        const std::string size = std::to_string(HttpStream::HttpLocalCache::PAGE_SIZE * 2);
        LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
            {
                std::string response = "HTTP/1.1 200 OK\r\nContent-Length: " + size + "\r\nConnection: close\r\n\r\n";
                return HasHeader(request, "Range: bytes=") ? response + "01234" : response;
            });
        Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");

        LARGE_INTEGER seek{};
        seek.QuadPart = HttpStream::HttpLocalCache::PAGE_SIZE;
        REQUIRE(stream->Seek(seek, STREAM_SEEK_SET, nullptr) == S_OK);

        std::string buffer(10, '\0');
        ULONG read = 0;
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == HRESULT_FROM_WIN32(ERROR_NO_RANGES_PROCESSED));
    }
}

TEST_CASE("HttpStream_ProxyContentRange", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    // The size comes from the initial HEAD request, so the requested range is always 0-9.
    const std::string content = "0123456789";

    // The server uses the header from another thread, so it must be set before it starts.
    auto startProxy = [&](const std::string& contentRange)
        {
            return std::make_unique<LoopbackHttpServer>([=](const LoopbackHttpServer::Request& request)
                {
                    std::string contentLength = "Content-Length: " + std::to_string(content.size()) + "\r\nConnection: close\r\n\r\n";
                    if (!HasHeader(request, "Range: bytes="))
                    {
                        return "HTTP/1.1 200 OK\r\n" + contentLength;
                    }

                    return "HTTP/1.1 206 Partial Content\r\n" + contentRange + contentLength + content;
                });
        };

    std::string buffer(content.size(), '\0');
    ULONG read = 0;

    SECTION("Valid")
    {
        std::string contentRange = GENERATE(
            "Content-Range: bytes 0-9/10\r\n"s,
            "Content-Range: bytes 0-9/*\r\n"s);
        CAPTURE(contentRange);

        auto proxy = startProxy(contentRange);
        Settings::Network().SetProxyUri(proxy->Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");
        REQUIRE(SUCCEEDED(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read)));
        REQUIRE(read == content.size());
        REQUIRE(buffer == content);
    }

    SECTION("Invalid")
    {
        std::string contentRange = GENERATE(
            // Missing
            ""s,
            // Malformed
            "Content-Range: bytes\r\n"s,
            "Content-Range: bytes 0-9\r\n"s,
            "Content-Range: bytes 0-9/\r\n"s,
            "Content-Range: bytes 0-9/10x\r\n"s,
            "Content-Range: bytes -9/10\r\n"s,
            "Content-Range: bytes 9-0/10\r\n"s,
            "Content-Range: bytes */10\r\n"s,
            "Content-Range: items 0-9/10\r\n"s,
            "Content-Range: bytes 0-99999999999999999999/10\r\n"s,
            // Past the end of the file
            "Content-Range: bytes 0-9/5\r\n"s,
            // Different offset than requested
            "Content-Range: bytes 10-19/20\r\n"s,
            // Only part of what was requested
            "Content-Range: bytes 0-4/10\r\n"s,
            "Content-Range: bytes 0-4/*\r\n"s,
            // More than what was requested
            "Content-Range: bytes 0-19/20\r\n"s);
        CAPTURE(contentRange);

        auto proxy = startProxy(contentRange);
        Settings::Network().SetProxyUri(proxy->Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == HRESULT_FROM_WIN32(ERROR_NO_RANGES_PROCESSED));
    }

    SECTION("Different size than before")
    {
        auto proxy = startProxy("Content-Range: bytes 0-9/20\r\n");
        Settings::Network().SetProxyUri(proxy->Url("127.0.0.1", ""));

        auto stream = GetReadOnlyStreamFromURI("http://winget-proxy-test.invalid/source2.msix");
        REQUIRE(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read) == APPINSTALLER_CLI_ERROR_DOWNLOAD_SIZE_MISMATCH);
    }
}

// Checks that HTTPS requests are sent to the proxy, without needing a certificate that is trusted by the machine.
// HttpStream_ProxyHttpsTunnel covers requests that go all the way through the tunnel.
TEST_CASE("HttpStream_ProxyHttpsConnect", "[HttpStream]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    LoopbackHttpServer proxy([](const LoopbackHttpServer::Request&)
        {
            return "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"s;
        });
    Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

    const std::string url = "https://winget-proxy-test.invalid/source2.msix";

    SECTION("Headers")
    {
        REQUIRE_THROWS(GetHeaders(url));
    }

    SECTION("Stream")
    {
        REQUIRE_THROWS(GetReadOnlyStreamFromURI(url));
    }

    // Only a CONNECT request has just the host and port as its target
    auto requests = proxy.Requests();
    REQUIRE(!requests.empty());
    for (const auto& request : requests)
    {
        REQUIRE(request.Path == "winget-proxy-test.invalid:443");
    }
}

// Hidden by default because the tunnel needs direct access to the internet.
TEST_CASE("HttpStream_ProxyHttpsTunnel", "[.ExternalNetwork]")
{
    auto originalProxy = Settings::Network().GetProxyUri();
    auto restoreProxy = wil::scope_exit([&] { Settings::Network().SetProxyUri(originalProxy); });

    // WinINet can keep connections open for reuse, so the tunnels must be told to stop before destroying the proxy.
    std::atomic<bool> stopTunnels = false;
    LoopbackHttpServer proxy([&](const LoopbackHttpServer::Request& request)
        {
            RunTunnel(request, "cdn.winget.microsoft.com", stopTunnels);
            return ""s;
        });
    auto stopOnExit = wil::scope_exit([&] { stopTunnels = true; });
    Settings::Network().SetProxyUri(proxy.Url("127.0.0.1", ""));

    auto requireOnlyTunnels = [&]()
        {
            auto requests = proxy.Requests();
            REQUIRE(!requests.empty());
            for (const auto& request : requests)
            {
                REQUIRE(request.Path == "cdn.winget.microsoft.com:443");
            }
        };

    const std::string url = "https://cdn.winget.microsoft.com/cache/source2.msix";

    SECTION("Headers")
    {
        REQUIRE(!GetHeaders(url).empty());
        requireOnlyTunnels();
    }

    SECTION("Range")
    {
        auto stream = GetReadOnlyStreamFromURI(url);

        // An MSIX is a ZIP file, which starts with this signature
        std::string buffer(4, '\0');
        ULONG read = 0;
        REQUIRE(SUCCEEDED(stream->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read)));
        REQUIRE(read == buffer.size());
        REQUIRE(buffer == "PK\x03\x04");
        requireOnlyTunnels();
    }
}

TEST_CASE("CacheControl", "[Downloader]")
{
    SECTION("Empty")
    {
        CacheControlPolicy test{ L"" };
        REQUIRE(!test.Present);
    }
    SECTION("Space")
    {
        CacheControlPolicy test{ L" " };
        REQUIRE(!test.Present);
    }
    SECTION("Standard")
    {
        CacheControlPolicy test{ L"public, max-age=77287" };
        REQUIRE(test.Present);
        REQUIRE(test.Public);
        REQUIRE(!test.NoCache);
        REQUIRE(!test.NoStore);
        REQUIRE(test.MaxAge == 77287);
    }
    SECTION("All")
    {
        CacheControlPolicy test{ L"public, no-cache, no-store, max-age = 77" };
        REQUIRE(test.Present);
        REQUIRE(test.Public);
        REQUIRE(test.NoCache);
        REQUIRE(test.NoStore);
        REQUIRE(test.MaxAge == 77);
    }
    SECTION("Casing")
    {
        CacheControlPolicy test{ L"Public, Max-Age=42" };
        REQUIRE(test.Present);
        REQUIRE(test.Public);
        REQUIRE(!test.NoCache);
        REQUIRE(!test.NoStore);
        REQUIRE(test.MaxAge == 42);
    }
    SECTION("Unknown")
    {
        CacheControlPolicy test{ L"public, max-age=77287, not-real" };
        REQUIRE(test.Present);
        REQUIRE(test.Public);
        REQUIRE(!test.NoCache);
        REQUIRE(!test.NoStore);
        REQUIRE(test.MaxAge == 77287);
    }
    SECTION("MaxAge Negative")
    {
        CacheControlPolicy test{ L"max-age=-1" };
        REQUIRE(test.MaxAge == CacheControlPolicy::MaximumMaxAge);
    }
    SECTION("MaxAge not a number")
    {
        CacheControlPolicy test{ L"max-age=FOO" };
        REQUIRE(test.MaxAge == 0);
    }
}
