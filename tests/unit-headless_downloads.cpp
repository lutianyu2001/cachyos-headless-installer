// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/downloads.hpp"
#include "headless/files.hpp"
#include "headless/signals.hpp"

#include <netinet/in.h>  // for sockaddr_in
#include <stdlib.h>      // for mkdtemp
#include <sys/socket.h>  // for socket, bind, listen, accept, recv, send, shutdown
#include <unistd.h>      // for close

#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

const std::string kSumA(64, 'a');
const std::string kSumB(64, 'b');

auto servers(const std::string& repository) -> std::vector<std::string> {
    if (repository == "core") {
        return {"https://one.example/core/os/x86_64", "https://two.example/core/os/x86_64"};
    }
    return {};
}

// A web server on this computer. What it answers depends on the file's name: `missing` is not there, `wrong` has
// another content than it should, and `slow` stops halfway for as long as `held` is set. Every other file is
// `kContent`, in one piece whatever part is asked for.
constexpr auto kContent = "12345"sv;
const std::string kContentSum{"5994471abb01112afcc18159f6cc74b4f511b99806da59b3caf5a9c173cacfc5"};

class Server final {
 public:
    Server() {
        ::sockaddr_in address{};
        address.sin_family      = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::socklen_t size        = sizeof address;
        REQUIRE_EQ(::bind(m_socket, reinterpret_cast<::sockaddr*>(&address), size), 0);
        REQUIRE_EQ(::listen(m_socket, 64), 0);
        REQUIRE_EQ(::getsockname(m_socket, reinterpret_cast<::sockaddr*>(&address), &size), 0);
        m_url    = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port));
        m_thread = std::jthread{[this] {
            std::vector<std::jthread> answers{};
            for (int client = 0; (client = ::accept(m_socket, nullptr, nullptr)) >= 0;) {
                answers.emplace_back([this, client] { answer(client); });
            }
        }};
    }
    ~Server() {
        held = false;
        ::shutdown(m_socket, SHUT_RDWR);
        m_thread.join();
        ::close(m_socket);
    }
    Server(const Server&)                    = delete;
    Server(Server&&)                         = delete;
    auto operator=(const Server&) -> Server& = delete;
    auto operator=(Server&&) -> Server&      = delete;

    [[nodiscard]] auto url() const -> const std::string& { return m_url; }

    std::atomic<bool> held{false};
    std::atomic<int> requests{0};

 private:
    void answer(int client) {
        std::string request{};
        for (char ch{}; !request.ends_with("\r\n\r\n") && ::recv(client, &ch, 1, 0) == 1;) {
            request += ch;
        }
        ++requests;
        const auto send = [client](std::string_view text) { static_cast<void>(::send(client, text.data(), text.size(), MSG_NOSIGNAL)); };
        const std::string head{"\r\nConnection: close\r\nContent-Length: "};
        if (request.contains("/missing")) {
            send("HTTP/1.1 404 Not Found" + head + "0\r\n\r\n");
        } else if (request.contains("/wrong")) {
            send("HTTP/1.1 200 OK" + head + "5\r\n\r\n54321");
        } else {
            send("HTTP/1.1 200 OK" + head + std::to_string(kContent.size()) + "\r\n\r\n");
            send(kContent.substr(0, 2));
            while (request.contains("/slow") && held) {
                std::this_thread::sleep_for(std::chrono::milliseconds{10});
            }
            send(kContent.substr(2));
        }
        ::close(client);
    }

    int m_socket{::socket(AF_INET, SOCK_STREAM, 0)};
    std::string m_url{};
    std::jthread m_thread{};
};

}  // namespace

TEST_CASE("listed packages test") {
    SECTION("each line is a package with its servers") {
        const auto printed = "core\tless-1:692-1-x86_64.pkg.tar.zst\t123\t" + kSumA + "\tc2ln\ncore\tzlib-1.3-1-x86_64.pkg.tar.zst\t4567890123\t" + kSumB + "\tc2ln\n";
        const auto packages = headless::listed_packages(printed, servers);
        REQUIRE(packages.has_value());
        REQUIRE_EQ(packages->size(), 2);
        CHECK_EQ((*packages)[0].name, "less-1:692-1-x86_64.pkg.tar.zst");
        CHECK_EQ((*packages)[0].size, 123);
        CHECK_EQ((*packages)[0].sha256, kSumA);
        CHECK_EQ((*packages)[0].servers.size(), 2);
        CHECK_EQ((*packages)[1].size, 4567890123);
        CHECK_EQ(headless::bytes_of(*packages), 4567890246);
    }
    SECTION("a signature the database lacks is a file of its own") {
        const auto packages = headless::listed_packages("core\tless-1-1-any.pkg.tar.zst\t123\t" + kSumA + "\t\n", servers);
        REQUIRE(packages.has_value());
        REQUIRE_EQ(packages->size(), 2);
        CHECK_EQ((*packages)[1].name, "less-1-1-any.pkg.tar.zst.sig");
        CHECK_EQ((*packages)[1].size, 0);
        CHECK_EQ((*packages)[1].servers.size(), 2);
    }
    SECTION("nothing printed is no package") {
        const auto packages = headless::listed_packages("", servers);
        REQUIRE(packages.has_value());
        CHECK(packages->empty());
    }
    SECTION("a line of another form is an error") {
        for (const auto& line : {"error: target not found: nothing"s, "core\ta.pkg\t12\tnone\ts"s, "core\ta.pkg\t12x\t" + kSumA + "\ts",
                 "core\ta.pkg\t\t" + kSumA + "\ts", "core\t../a.pkg\t12\t" + kSumA + "\ts", "core\ta.pkg\t12\t" + kSumA, "core\ta.pkg\t12\t" + kSumA + "\ts\tmore"}) {
            CAPTURE(line);
            CHECK_FALSE(headless::listed_packages(line, servers).has_value());
        }
    }
    SECTION("a repository without a server is an error") {
        const auto packages = headless::listed_packages("other\ta.pkg\t12\t" + kSumA + "\ts", servers);
        REQUIRE_FALSE(packages.has_value());
        CHECK(packages.error().contains("\"other\""));
    }
}

TEST_CASE("kept name test") {
    CHECK_EQ(headless::kept_name("less-1:692-1-x86_64.pkg.tar.zst"), "less-1%3A692-1-x86_64.pkg.tar.zst");
    CHECK_EQ(headless::kept_name("gcc-16.2.1+r501-2-x86_64_v3.pkg.tar.zst"), "gcc-16.2.1+r501-2-x86_64_v3.pkg.tar.zst");
    for (const auto name : {"a"sv, ""sv, "less-1:692"sv, "a%3Ab"sv, "%"sv, "%:25%"sv, "::"sv}) {
        CAPTURE(name);
        CHECK_EQ(headless::real_name(headless::kept_name(name)), name);
        CHECK_FALSE(headless::kept_name(name).contains(':'));
    }
}

TEST_CASE("missing files test") {
    std::string directory{"/tmp/downloads-XXXXXX"};
    REQUIRE(::mkdtemp(directory.data()) != nullptr);
    REQUIRE(headless::write_file(directory + "/whole-1%3A1.pkg", "12345"));
    REQUIRE(headless::write_file(directory + "/short.pkg", "123"));
    const std::vector<headless::Download> downloads{
        {.name = "whole-1:1.pkg", .size = 5}, {.name = "small.pkg", .size = 1}, {.name = "short.pkg", .size = 5}, {.name = "large.pkg", .size = 900}, {.name = "small.pkg", .size = 1}};
    const auto missing = headless::missing_from(directory, downloads);
    REQUIRE_EQ(missing.size(), 3);
    CHECK_EQ(missing[0].name, "large.pkg");
    CHECK_EQ(missing[1].name, "short.pkg");
    CHECK_EQ(missing[2].name, "small.pkg");
    CHECK_EQ(headless::missing_from(directory + "/none", downloads).size(), 4);
    fs::remove_all(directory);
}

TEST_CASE("fetch test") {
    std::string directory{"/tmp/downloads-XXXXXX"};
    REQUIRE(::mkdtemp(directory.data()) != nullptr);
    const auto files = directory + "/files";
    const auto state = directory + "/state";
    Server server{};
    const auto file = [&server](std::string name) {
        return headless::Download{.name = std::move(name), .size = kContent.size(), .sha256 = kContentSum, .servers = {server.url()}};
    };

    SECTION("what is not there whole is downloaded, under the name it is kept by") {
        REQUIRE(headless::fetch({file("a.pkg"), file("b-1:2+3.pkg"), {.name = "a.pkg.sig", .servers = {server.url()}}}, files, state).has_value());
        CHECK_EQ(headless::read_file(files + "/a.pkg"), kContent);
        CHECK_EQ(headless::read_file(files + "/b-1%3A2+3.pkg"), kContent);
        CHECK_EQ(headless::read_file(files + "/a.pkg.sig"), kContent);
        const int before = server.requests;
        REQUIRE(headless::fetch({file("a.pkg")}, files, state).has_value());
        CHECK_EQ(server.requests, before);
        REQUIRE(headless::write_file(files + "/a.pkg", "1"));
        REQUIRE(headless::fetch({file("a.pkg")}, files, state).has_value());
        CHECK_EQ(headless::read_file(files + "/a.pkg"), kContent);
    }
    SECTION("an empty file is replaced though its size is not known") {
        auto unsized = file("a.pkg");
        unsized.size = 0;
        fs::create_directories(files);
        REQUIRE(headless::write_file(files + "/a.pkg", ""));
        REQUIRE(headless::fetch({unsized}, files, state).has_value());
        CHECK_EQ(headless::read_file(files + "/a.pkg"), kContent);
    }
    SECTION("the next server is asked for what one does not have") {
        auto moved    = file("a.pkg");
        moved.servers = {server.url() + "/missing", server.url()};
        REQUIRE(headless::fetch({moved}, files, state).has_value());
        CHECK_EQ(headless::read_file(files + "/a.pkg"), kContent);
    }
    SECTION("the files that fail are named, and the others are there") {
        const auto failed = headless::fetch({file("a.pkg"), file("missing.pkg"), file("wrong.pkg")}, files, state);
        REQUIRE_FALSE(failed.has_value());
        CAPTURE(failed.error());
        CHECK(failed.error().starts_with("2 of 3 files could not be downloaded: \"missing.pkg\" ("));
        CHECK(failed.error().contains("), \"wrong.pkg\" ("));
        CHECK_FALSE(failed.error().contains("()"));
        CHECK(fs::exists(files + "/a.pkg"));
        CHECK_FALSE(fs::exists(files + "/wrong.pkg"));
        CHECK_FALSE(fs::exists(files + "/wrong.pkg.part"));
    }
    SECTION("a signal stops it, and it goes on later") {
        headless::watch_signals();
        server.held = true;
        const std::jthread person{[&server] {
            while (server.requests == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds{10});
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{500});
            ::kill(::getpid(), SIGINT);
        }};
        const auto stopped = headless::fetch({file("slow.pkg")}, files, state);
        REQUIRE_FALSE(stopped.has_value());
        CHECK_EQ(stopped.error(), "the download was stopped");
        CHECK(fs::exists(files + "/slow.pkg.part"));
        CHECK_FALSE(fs::exists(files + "/slow.pkg"));
        headless::forget_signal();
        server.held = false;
        REQUIRE(headless::fetch({file("slow.pkg")}, files, state).has_value());
        CHECK_EQ(headless::read_file(files + "/slow.pkg"), kContent);
    }
    fs::remove_all(directory);
}

TEST_CASE("signature text test") {
    CHECK_EQ(headless::from_base64("iHUEABYKAB0="), std::string("\x88\x75\x04\x00\x16\x0a\x00\x1d", 8));
    CHECK_EQ(headless::from_base64("YWJj"), "abc");
    CHECK_EQ(headless::from_base64("YQ=="), "a");
    CHECK_EQ(headless::from_base64("+/+/"), "\xfb\xff\xbf");
    CHECK(headless::from_base64("").empty());
    CHECK(headless::from_base64("abc").empty());
    CHECK(headless::from_base64("ab c").empty());
}
