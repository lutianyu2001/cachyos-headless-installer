// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/files.hpp"
#include "headless/ssh_keys.hpp"

#include <stdlib.h>  // for mkdtemp

#include <filesystem>
#include <string>

using namespace std::string_literals;

TEST_CASE("the public keys that may log in")
{
    std::string directory{"/tmp/unit-headless-ssh.XXXXXX"};
    REQUIRE(::mkdtemp(directory.data()) != nullptr);
    REQUIRE(headless::write_file(directory + "/one.pub", "ssh-ed25519 AAAAone me@here\n"));
    REQUIRE(headless::write_file(directory + "/secret", "-----BEGIN OPENSSH PRIVATE KEY-----\nmade up\n-----END OPENSSH PRIVATE KEY-----\n"));
    REQUIRE(headless::write_file(directory + "/other", "nothing of the kind\n"));
    REQUIRE(headless::write_file(directory + "/empty", "# no key\n"));
    const auto keys  = [&](const std::string& text) { return headless::authorized_keys(text, directory).value_or("wrong"); };
    const auto error = [&](const std::string& text) {
        const auto read = headless::authorized_keys(text, directory);
        return read ? ""s : read.error();
    };

    CHECK(keys("").empty());
    CHECK(keys("ssh-ed25519 AAAAtwo") == "ssh-ed25519 AAAAtwo\n");
    CHECK(keys("one.pub") == "ssh-ed25519 AAAAone me@here\n");
    CHECK(keys(directory + "/one.pub") == "ssh-ed25519 AAAAone me@here\n");
    CHECK(keys("\n# mine\none.pub\nfrom=\"10.0.0.0/8\" ecdsa-sha2-nistp256 AAAAthree\n")
        == "ssh-ed25519 AAAAone me@here\nfrom=\"10.0.0.0/8\" ecdsa-sha2-nistp256 AAAAthree\n");

    CHECK(error("missing.pub") == "`ssh_authorized_keys`: neither a public key nor a file that is there: " + directory + "/missing.pub");
    CHECK(error("secret").contains("this is a private key"));
    CHECK(error("other").contains("not every line of this file is a public key"));
    CHECK(error("empty").contains("no public key in this file"));
    std::filesystem::remove_all(directory);
}
