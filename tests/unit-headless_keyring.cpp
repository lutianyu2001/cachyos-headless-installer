// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/keyring.hpp"

TEST_CASE("the portal for secrets is the keyring's")
{
    using headless::with_secret_portal;
    // as KDE ships it
    CHECK(with_secret_portal("[preferred]\ndefault=kde\norg.freedesktop.impl.portal.Settings=kde;gtk;\n"
                             "org.freedesktop.impl.portal.Secret=kwallet\norg.freedesktop.impl.portal.Notification=plasmanotify\n",
              "gnome-keyring")
        == "[preferred]\norg.freedesktop.impl.portal.Secret=gnome-keyring\ndefault=kde\n"
           "org.freedesktop.impl.portal.Settings=kde;gtk;\norg.freedesktop.impl.portal.Notification=plasmanotify\n");
    // one that says nothing about secrets, and none at all
    CHECK(with_secret_portal("# KDE\n[preferred]\ndefault=kde\n", "gnome-keyring")
        == "# KDE\n[preferred]\norg.freedesktop.impl.portal.Secret=gnome-keyring\ndefault=kde\n");
    CHECK(with_secret_portal("", "gnome-keyring") == "[preferred]\norg.freedesktop.impl.portal.Secret=gnome-keyring\ndefault=kde\n");
}

TEST_CASE("logging in opens oo7's keyring")
{
    using headless::with_oo7_login;
    CHECK(with_oo7_login("#%PAM-1.0\n# pam_gnome_keyring.so\nauth        include     system-login\n-auth       optional    pam_gnome_keyring.so\n"
                         "-auth       optional    pam_kwallet5.so\n-session    optional    pam_gnome_keyring.so    auto_start\n")
        == "#%PAM-1.0\n# pam_gnome_keyring.so\nauth        include     system-login\n-auth       optional    pam_oo7.so\n"
           "-auth       optional    pam_kwallet5.so\n-session    optional    pam_oo7.so    auto_start\n");
    // the files that have nothing to do with it are left alone
    CHECK(with_oo7_login("#%PAM-1.0\n# pam_gnome_keyring.so\nauth include system-login\n").empty());
    CHECK(with_oo7_login("").empty());
}
