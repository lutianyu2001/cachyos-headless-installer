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
