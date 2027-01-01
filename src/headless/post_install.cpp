// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/post_install.hpp"
#include "headless/files.hpp"
#include "headless/keyboard.hpp"
#include "headless/keyring.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"
#include "headless/scripts.hpp"
#include "headless/stock.hpp"

#include <sys/stat.h>  // for chmod, chown
#include <unistd.h>    // for chown

#include <algorithm>   // for find_if, sort, any_of, contains
#include <cctype>      // for tolower
#include <filesystem>  // for directory_iterator, exists, is_symlink, copy_file
#include <ranges>      // for views::drop
#include <regex>       // for regex, regex_replace, regex_search
#include <tuple>       // for tuple
#include <utility>     // for pair

#include <fmt/format.h>
#include <fmt/ranges.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

using Result = std::expected<void, std::string>;

constexpr char kOtherBootLoaderScript[] = {
#embed "grub/31_other_boot_loaders"
};
constexpr std::string_view kOtherBootLoaders{kOtherBootLoaderScript, sizeof(kOtherBootLoaderScript)};

auto wrong(std::string text) noexcept -> Result {
    return std::unexpected(std::move(text));
}

auto lower(std::string_view text) noexcept -> std::string {
    std::string result{text};
    std::ranges::transform(result, result.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
    return result;
}

// a text as it stands in a regular expression, matching itself
auto literal(std::string_view text) -> std::string {
    std::string result{};
    for (const char ch : text) {
        if (R"(\^$.|?*+()[]{})"sv.contains(ch)) {
            result += '\\';
        }
        result += ch;
    }
    return result;
}

// a text as it stands in the replacement of `regex_replace`
auto replacement(std::string_view text) -> std::string {
    std::string result{};
    for (const char ch : text) {
        if (ch == '$') {
            result += '$';
        }
        result += ch;
    }
    return result;
}

// the names of the files with this ending in a directory, without the ending, sorted
auto names_in(const std::string& directory, std::string_view ending) noexcept -> std::vector<std::string> {
    std::vector<std::string> names{};
    std::error_code failed{};
    for (const auto& entry : fs::directory_iterator{directory, failed}) {
        const auto name = entry.path().filename().string();
        if (name.ends_with(ending)) {
            names.push_back(name.substr(0, name.size() - ending.size()));
        }
    }
    std::ranges::sort(names);
    return names;
}

class Setup final {
 public:
    Setup(const Prepared& prepared, std::string shared, std::string root) noexcept
      : m_prepared(prepared), m_settings(prepared.settings), m_shared(std::move(shared)), m_root(std::move(root)) { }

    auto all() -> Result {
        for (const auto step : {&Setup::passwords, &Setup::user, &Setup::ssh_server, &Setup::ssh_host_keys, &Setup::network_connections, &Setup::numbers_and_dates,
                 &Setup::directory_modes, &Setup::firewall, &Setup::login_screen, &Setup::first_session, &Setup::keyboard, &Setup::keyring, &Setup::system_log,
                 &Setup::kernel_crash_logs, &Setup::boot_menu, &Setup::file_systems, &Setup::rebuild, &Setup::servers,
                 &Setup::scripts}) {
            if (auto done = (this->*step)(); !done) {
                return done;
            }
        }
        return {};
    }

 private:
    // runs a command in the new system
    auto in_root(std::vector<std::string> command, std::string_view input = {}) const noexcept -> bool {
        command.insert(command.begin(), {"arch-chroot", m_root});
        return run(command, {.input = input, .show = true}).ok();
    }

    auto passwords() -> Result {
        msg2("passwords");
        const auto set = [&](std::string_view user, const std::string& hash) {
            return hash.empty() ? in_root({"chpasswd"}, fmt::format("{}:{}\n", user, m_prepared.password))
                                : in_root({"chpasswd", "-e"}, fmt::format("{}:{}\n", user, hash));
        };
        // root's is the user's, unless root has one of its own
        const bool none = m_settings.user_without_password;
        if (!(none ? in_root({"passwd", "-d", m_settings.user_name}) : set(m_settings.user_name, m_settings.password_hash))
            || !set("root"sv, m_settings.root_password_hash.empty() ? m_settings.password_hash : m_settings.root_password_hash)) {
            return wrong("could not set the passwords");
        }
        if (!m_settings.full_name.empty() && !in_root({"usermod", "-c", m_settings.full_name, m_settings.user_name})) {
            return wrong("could not set the user's full name");
        }
        return {};
    }

    auto ssh_host_keys() -> Result {
        const auto keys = m_shared + "/ssh";
        std::error_code failed{};
        if (!fs::is_directory(keys, failed)) {
            return {};
        }
        msg2("SSH host keys");
        for (const auto& entry : fs::directory_iterator{keys, failed}) {
            const auto name = entry.path().filename().string();
            if (!name.starts_with("ssh_host_"sv)) {
                continue;
            }
            const auto to = fmt::format("{}/etc/ssh/{}", m_root, name);
            fs::create_directories(m_root + "/etc/ssh", failed);
            if (!write_file(to, read_file(entry.path().string()), 0600) || ::chown(to.c_str(), 0, 0) != 0
                || ::chmod(to.c_str(), name.ends_with(".pub"sv) ? 0644 : 0600) != 0) {
                return wrong(fmt::format("could not write \"{}\"", to));
            }
        }
        return {};
    }

    auto numbers_and_dates() -> Result {
        const auto& locale = m_settings.numbers_dates_locale;
        if (locale.empty() || locale == m_settings.locale) {
            return {};
        }
        msg2(fmt::format("formats of dates and numbers: {}", locale));
        auto generated = TextFile::load(m_root + "/etc/locale.gen");
        const std::regex commented{fmt::format("^#[[:space:]]*({}[[:space:]])", literal(locale))};
        bool there{false};
        for (auto& line : generated.lines) {
            line  = std::regex_replace(line, commented, "$1");
            there = there || (line.starts_with(locale) && line.size() > locale.size() && std::isspace(static_cast<unsigned char>(line[locale.size()])) != 0);
        }
        if (!there) {
            return wrong(fmt::format("`numbers_dates_locale`: no such locale: {}", locale));
        }
        if (!generated.save() || !in_root({"locale-gen"})) {
            return wrong("could not generate the locale");
        }
        auto conf = TextFile::load(m_root + "/etc/locale.conf");
        const auto names = {"ADDRESS"sv, "IDENTIFICATION"sv, "MEASUREMENT"sv, "MONETARY"sv, "NAME"sv, "NUMERIC"sv, "PAPER"sv,
            "TELEPHONE"sv, "TIME"sv};
        std::erase_if(conf.lines, [&](const std::string& line) {
            return std::ranges::any_of(names, [&](std::string_view name) { return line.starts_with(fmt::format("LC_{}=", name)); });
        });
        for (const auto name : names) {
            conf.lines.push_back(fmt::format("LC_{}={}", name, locale));
        }
        return conf.save() ? Result{} : wrong("could not write \"/etc/locale.conf\"");
    }

    // the installer's subvolumes and the file systems of other partitions come with the mode of a new directory, not
    // the one their directories have in a package
    auto directory_modes() -> Result {
        if (::chmod((m_root + "/root").c_str(), 0750) != 0 || ::chmod((m_root + "/tmp").c_str(), 01777) != 0
            || ::chmod((m_root + "/var/tmp").c_str(), 01777) != 0) {
            return wrong("could not set the modes of \"/root\", \"/tmp\" and \"/var/tmp\"");
        }
        return {};
    }

    // The installer has set the firewall up as CachyOS has it; what the settings say goes on top. Only the new
    // system's files are written: what is loaded now is the host's firewall.
    auto firewall() -> Result {
        const auto wanted = with_ssh_ports(m_settings.firewall, ssh_ports_of(m_settings));
        if (wanted.program == "none"sv) {
            return {};
        }
        msg2("firewall");
        if (wanted.program == "firewalld"sv) {
            return wanted.customized() ? firewalld(wanted) : Result{};
        }
        const auto conf = m_root + "/etc/ufw/ufw.conf";
        if (wanted.customized()) {
            // an enabled ufw would also load each rule
            if (!ufw_enabled(conf, false)) {
                return wrong("could not write \"/etc/ufw/ufw.conf\"");
            }
            const auto profiles = ufw_profiles(wanted);
            if (!profiles.empty() && !write_file(m_root + "/etc/ufw/applications.d/cachyos-headless-installer", profiles)) {
                return wrong("could not write \"/etc/ufw/applications.d/cachyos-headless-installer\"");
            }
            for (auto command : ufw_commands(wanted)) {
                // ufw looks at the kernel's firewall all the same: a network namespace of its own has an empty one
                command.insert(command.begin(), {"unshare", "--net", "--"});
                if (!in_root(command)) {
                    return wrong("could not give ufw the rules of the settings");
                }
            }
        }
        // `ufw enable` fails where it cannot load the rules, before it has written the setting down
        return ufw_enabled(conf, true) ? Result{} : wrong("could not turn the firewall on in \"/etc/ufw/ufw.conf\"");
    }

    static auto ufw_enabled(const std::string& conf, bool enabled) noexcept -> bool {
        const auto setting = enabled ? "ENABLED=yes"sv : "ENABLED=no"sv;
        auto file          = TextFile::load(conf);
        for (auto& line : file.lines) {
            if (line.starts_with("ENABLED="sv)) {
                line = setting;
            }
        }
        return file.has(setting) && file.save();
    }

    auto firewalld(const Firewall& wanted) const -> Result {
        std::error_code failed{};
        const auto directory = m_root + "/etc/firewalld/services";
        fs::create_directories(directory, failed);
        for (const auto& [name, content] : firewalld_services(wanted)) {
            if (!write_file(fmt::format("{}/{}.xml", directory, name), content)) {
                return wrong(fmt::format("could not write \"/etc/firewalld/services/{}.xml\"", name));
            }
        }
        for (const auto& command : firewalld_commands(wanted)) {
            if (!in_root(command)) {
                return wrong("could not give firewalld the rules of the settings");
            }
        }
        return {};
    }

    // The session of the first desktop, which a login screen starts with: the one named as the desktop, else
    // one whose name starts with the desktop's or starts it (i3 for `i3wm`), else the first
    // there is.
    auto session() const noexcept -> std::string {
        auto sessions      = names_in(m_root + "/usr/share/xsessions", ".desktop"sv);
        const auto wayland = names_in(m_root + "/usr/share/wayland-sessions", ".desktop"sv);
        sessions.insert(sessions.end(), wayland.begin(), wayland.end());
        const auto& desktop = m_settings.desktops.front();
        std::string starts{};
        std::string inside{};
        for (const auto& name : sessions) {
            const auto plain = lower(name);
            if (plain == desktop) {
                return name;
            }
            if (plain.starts_with(desktop) && starts.empty()) {
                starts = name;
            }
            if (desktop.starts_with(plain) && name.size() > inside.size()) {
                inside = name;
            }
        }
        if (!starts.empty()) {
            return starts;
        }
        if (!inside.empty()) {
            return inside;
        }
        return sessions.empty() ? std::string{} : sessions.front();
    }

    auto login_screen() -> Result {
        std::error_code failed{};
        const auto to_start = session();
        const bool several  = m_settings.desktops.size() > 1;

        // LightDM starts its GTK greeter unless it is told another one; a desktop that comes with another one
        // (Openbox) would have no login screen. The graphical installer names the installed greeter the same way.
        const auto lightdm = m_root + "/etc/lightdm/lightdm.conf";
        if (fs::is_regular_file(lightdm, failed)) {
            auto conf = TextFile::load(lightdm);
            const auto greeters = names_in(m_root + "/usr/share/xgreeters", ".desktop"sv);
            if (!greeters.empty() && std::ranges::find(greeters, "lightdm-gtk-greeter"s) == greeters.end()) {
                const auto setting = fmt::format("greeter-session={}", greeters.front());
                msg2(fmt::format("login screen: {}", greeters.front()));
                const std::regex unset{"^#?greeter-session=.*"};
                for (auto& line : conf.lines) {
                    if (std::regex_match(line, unset)) {
                        line = setting;
                    }
                }
                if (!conf.has(setting)) {
                    const auto seat = std::ranges::find(conf.lines, "[Seat:*]"s);
                    if (seat == conf.lines.end()) {
                        return wrong("could not name the login screen in \"/etc/lightdm/lightdm.conf\"");
                    }
                    conf.lines.insert(seat + 1, setting);
                }
            }
            // LightDM logs the user in by itself only when it is told which session to start, as the graphical
            // installer tells it.
            const auto by_itself = std::ranges::find_if(conf.lines, [](const std::string& line) { return line.starts_with("autologin-user="sv); });
            if (by_itself != conf.lines.end() && !to_start.empty()) {
                const auto user = *by_itself;
                std::erase_if(conf.lines, [](const std::string& line) { return line.starts_with("autologin-session="sv); });
                conf.lines.insert(std::ranges::find(conf.lines, user) + 1, fmt::format("autologin-session={}", to_start));
            }
            // the one it offers a user who has not logged in yet
            if (several && !to_start.empty()) {
                std::erase_if(conf.lines, [](const std::string& line) { return line.starts_with("user-session="sv); });
                const auto seat = std::ranges::find(conf.lines, "[Seat:*]"s);
                if (seat == conf.lines.end()) {
                    return wrong("could not name the first desktop in \"/etc/lightdm/lightdm.conf\"");
                }
                conf.lines.insert(seat + 1, fmt::format("user-session={}", to_start));
            }
            if (!conf.save()) {
                return wrong("could not write \"/etc/lightdm/lightdm.conf\"");
            }
        }

        // ly, the login screen of the window managers, comes as a unit for each console, which the installer
        // does not enable. The graphical installer gives it the second console.
        const auto units = m_root + "/etc/systemd/system";
        if (fs::is_regular_file(m_root + "/usr/lib/systemd/system/ly@.service", failed) && !fs::is_symlink(units + "/display-manager.service", failed)) {
            msg2("login screen: ly");
            fs::remove(units + "/getty.target.wants/getty@tty2.service", failed);
            fs::create_directories(units + "/multi-user.target.wants", failed);
            const auto link = units + "/multi-user.target.wants/ly@tty2.service";
            fs::remove(link, failed);
            fs::create_symlink("/usr/lib/systemd/system/ly@.service", link, failed);
            if (failed) {
                return wrong("could not enable the login screen ly");
            }
            if (m_settings.autologin && !to_start.empty()) {
                auto conf       = TextFile::load(m_root + "/etc/ly/config.ini");
                const auto user = fmt::format("auto_login_user = {}", m_settings.user_name);
                const auto what = fmt::format("auto_login_session = {}", to_start);
                for (auto& line : conf.lines) {
                    if (line.starts_with("auto_login_user = "sv)) {
                        line = user;
                    } else if (line.starts_with("auto_login_session = "sv)) {
                        line = what;
                    }
                }
                if (!conf.has(user) || !conf.has(what) || !conf.save()) {
                    return wrong("could not set the automatic login in \"/etc/ly/config.ini\"");
                }
            }
        }
        return {};
    }

    // A login screen offers the session of the last login. Before the first one that is the first desktop's: LightDM
    // has a setting for it (`login_screen`), Plasma's login manager puts Plasma first and GDM GNOME, and for the
    // others it is written down as the session of a last login.
    auto first_session() -> Result {
        const auto name = session();
        if (m_settings.desktops.size() < 2 || name.empty()) {
            return {};
        }
        std::error_code failed{};
        const auto wayland  = fmt::format("/usr/share/wayland-sessions/{}.desktop", name);
        const auto x11      = fmt::format("/usr/share/xsessions/{}.desktop", name);
        const auto file     = fs::is_regular_file(m_root + x11, failed) ? x11 : wayland;
        const auto& user    = m_settings.user_name;
        const auto enabled  = fs::read_symlink(m_root + "/etc/systemd/system/display-manager.service", failed).filename().string();
        if (enabled == "sddm.service"sv) {
            const auto state = "/var/lib/sddm/state.conf"s;
            if (!in_root({"install", "-d", "-m", "750", "-o", "sddm", "-g", "sddm", "/var/lib/sddm"})
                || !write_file(m_root + state, fmt::format("[Last]\nSession={}\nUser={}\n", file, user))
                || !in_root({"chown", "sddm:sddm", state})) {
                return wrong(fmt::format("could not name the first desktop in \"{}\"", state));
            }
        } else if (enabled == "cosmic-greeter.service"sv) {
            std::string id{};
            for (const auto line : lines_of(read_file(m_root + "/etc/passwd"))) {
                if (line.starts_with(fmt::format("{}:", user))) {
                    const auto rest = line.substr(line.find(':', user.size() + 1) + 1);
                    id = rest.substr(0, rest.find(':'));
                }
            }
            // it goes by the name the session shows
            std::string shown{};
            for (const auto line : lines_of(read_file(m_root + file))) {
                if (shown.empty() && line.starts_with("Name="sv)) {
                    shown = trimmed(line.substr("Name="sv.size()));
                }
            }
            const auto home  = "/var/lib/cosmic-greeter"s;
            const auto state = home + "/.config/cosmic/com.system76.CosmicGreeter/v1";
            if (id.empty() || shown.empty() || !in_root({"install", "-d", "-m", "750", home}) || !in_root({"mkdir", "-p", state})
                || !write_file(m_root + state + "/users", fmt::format("{{{0}: (uid: {0}, last_session: Some(\"{1}\"))}}\n", id, shown))
                || !in_root({"chown", "-R", "cosmic-greeter:cosmic-greeter", home})) {
                return wrong(fmt::format("could not name the first desktop in \"{}/users\"", state));
            }
        }
        return {};
    }

    // what the keyboard has besides its layouts, which the installer has written down
    auto keyboard() -> Result {
        const auto wanted = keyboard_of(m_settings);
        if (wanted.model.empty() && wanted.variants.empty() && wanted.options.empty()) {
            return {};
        }
        msg2(fmt::format("keyboard: {}", wanted.layouts));
        auto x11 = TextFile::load(m_root + "/etc/X11/xorg.conf.d/00-keyboard.conf");
        auto vconsole = TextFile::load(m_root + "/etc/vconsole.conf");
        std::erase_if(vconsole.lines, [](const std::string& line) { return line.starts_with("XKB"sv); });
        vconsole.lines.push_back(fmt::format("XKBLAYOUT={}", wanted.layouts));
        auto after = std::ranges::find_if(x11.lines, [](const std::string& line) { return line.contains("Option \"XkbLayout\""sv); });
        if (after == x11.lines.end()) {
            return wrong("could not set the keyboard in \"/etc/X11/xorg.conf.d/00-keyboard.conf\"");
        }
        for (const auto& [x11_name, console_name, value] : {std::tuple{"XkbModel"sv, "XKBMODEL"sv, wanted.model},
                 std::tuple{"XkbVariant"sv, "XKBVARIANT"sv, wanted.variants}, std::tuple{"XkbOptions"sv, "XKBOPTIONS"sv, wanted.options}}) {
            if (!value.empty()) {
                after = x11.lines.insert(after + 1, fmt::format("        Option \"{}\" \"{}\"", x11_name, value));
                vconsole.lines.push_back(fmt::format("{}={}", console_name, value));
            }
        }
        if (!x11.save()) {
            return wrong("could not write \"/etc/X11/xorg.conf.d/00-keyboard.conf\"");
        }
        return vconsole.save() ? Result{} : wrong("could not write \"/etc/vconsole.conf\"");
    }

    auto user() -> Result {
        const auto& name = m_settings.user_name;
        if (!std::ranges::contains(m_settings.user_groups, "wheel"sv) && !in_root({"gpasswd", "-d", name, "wheel"})) {
            return wrong("could not take the user out of the group \"wheel\"");
        }
        if (m_prepared.target.authorized_keys.empty()) {
            return {};
        }
        msg2("SSH public keys");
        const auto directory = fmt::format("/home/{}/.ssh", name);
        const auto file      = directory + "/authorized_keys";
        if (!in_root({"install", "-d", "-m", "700", "-o", name, directory}) || !write_file(m_root + file, m_prepared.target.authorized_keys, 0600)
            || !in_root({"chmod", "600", file}) || !in_root({"chown", "-R", fmt::format("{}:", name), directory})) {
            return wrong(fmt::format("could not write \"{}\"", file));
        }
        return {};
    }

    auto ssh_server() -> Result {
        if (ssh_ports_of(m_settings).empty()) {
            return {};
        }
        msg2("SSH server");
        if (!m_settings.ssh_ports.empty()) {
            std::string conf{};
            for (const auto port : m_settings.ssh_ports.front()) {
                conf += fmt::format("Port {}\n", port);
            }
            if (!write_file(m_root + "/etc/ssh/sshd_config.d/10-ports.conf", conf)) {
                return wrong("could not write \"/etc/ssh/sshd_config.d/10-ports.conf\"");
            }
        }
        std::vector<std::string> enable{"systemctl", "enable", "sshd.service"};
        for (const auto& ports : ssh_ports_of(m_settings) | std::views::drop(1)) {
            const auto name = fmt::format("sshd-port-{}.service", ports.front());
            if (!write_file(m_root + "/etc/systemd/system/" + name, ssh_service(ports))) {
                return wrong(fmt::format("could not write \"/etc/systemd/system/{}\"", name));
            }
            enable.push_back(name);
        }
        return in_root(enable) ? Result{} : wrong("could not enable the SSH server");
    }

    // A server beside `sshd.service`, which is written as that one is. It reads the same configuration, whose ports
    // count for nothing where some are named on the command line.
    static auto ssh_service(const std::vector<int>& ports) -> std::string {
        return fmt::format(R"([Unit]
Description=OpenSSH Daemon on port {0}
Documentation=man:sshd(8) man:sshd_config(5)
After=network.target sshdgenkeys.service
Before=ssh-access.target
Wants=sshdgenkeys.service ssh-access.target
ReloadPropagatedFrom=sshd.service

[Service]
Type=notify-reload
ExecStart=/usr/bin/sshd -D -o PidFile=none -p {1}
KillMode=process
Restart=always

[Install]
WantedBy=multi-user.target
)", fmt::join(ports, " and "), fmt::join(ports, " -p "));
    }

    auto network_connections() -> Result {
        const auto& connections = m_prepared.target.connections;
        if (connections.empty()) {
            return {};
        }
        msg2("network connections");
        const auto directory = "/etc/NetworkManager/system-connections"s;
        if (!in_root({"install", "-d", "-m", "700", directory})) {
            return wrong(fmt::format("could not make \"{}\"", directory));
        }
        for (const auto& connection : connections) {
            // NetworkManager passes over one that others may read
            const auto to = fmt::format("{}{}/{}", m_root, directory, connection.file);
            if (!write_file(to, connection.content, 0600) || ::chmod(to.c_str(), 0600) != 0) {
                return wrong(fmt::format("could not write \"{}/{}\"", directory, connection.file));
            }
        }
        return {};
    }

    // KDE's programs know KWallet alone: it goes on answering them and hands what they save to the keyring. Programs in
    // a sandbox ask the desktop's portal, which KDE's settings send to KWallet's own store.
    auto keyring() -> Result {
        if (m_settings.keyring.empty()) {
            return {};
        }
        msg2(fmt::format("passwords that programs save: in \"{}\"", m_settings.keyring));
        const bool oo7     = m_settings.keyring == "oo7"sv;
        const auto portals = with_secret_portal(read_file(m_root + "/usr/share/xdg-desktop-portal/kde-portals.conf"),
            oo7 ? "oo7-portal"sv : std::string_view{m_settings.keyring});
        const auto directory = "/etc/xdg/xdg-desktop-portal"s;
        std::error_code failed{};
        fs::create_directories(m_root + directory, failed);
        for (const auto& [file, content] : {std::pair{"/etc/xdg/kwalletrc"s, "[KSecretD]\nEnabled=false\n"s}, std::pair{directory + "/kde-portals.conf", portals}}) {
            if (!write_file(m_root + file, content)) {
                return wrong(fmt::format("could not write \"{}\"", file));
            }
        }
        return oo7 ? oo7_login() : Result{};
    }

    // Login screens open the GNOME keyring by themselves, but not oo7's, and outside GNOME nothing starts it. A file in
    // /etc/pam.d counts before the one of the same name in /usr/lib/pam.d.
    auto oo7_login() -> Result {
        for (const auto* directory : {"/etc/pam.d", "/usr/lib/pam.d"}) {
            for (const auto& name : names_in(m_root + directory, ""sv)) {
                const auto own = fmt::format("/etc/pam.d/{}", name);
                std::error_code failed{};
                if (directory != "/etc/pam.d"sv && fs::exists(m_root + own, failed)) {
                    continue;
                }
                const auto pam = with_oo7_login(read_file(fmt::format("{}{}/{}", m_root, directory, name)));
                if (!pam.empty() && !write_file(m_root + own, pam)) {
                    return wrong(fmt::format("could not write \"{}\"", own));
                }
            }
        }
        return in_root({"systemctl", "--global", "enable", "oo7-daemon.service"}) ? Result{} : wrong("could not enable `oo7-daemon.service`");
    }

    // CachyOS sets a size of its own in /usr/lib/systemd/journald.conf.d/00-journal-size.conf; of the files that set
    // one, the last by name counts.
    auto system_log() -> Result {
        const auto& size = m_settings.system_log_max_size;
        if (size.empty()) {
            return {};
        }
        msg2(fmt::format("system log: at most {}", size));
        const auto directory = "/etc/systemd/journald.conf.d"s;
        const auto file      = directory + "/90-max-size.conf";
        std::error_code failed{};
        fs::create_directories(m_root + directory, failed);
        return write_file(m_root + file, fmt::format("[Journal]\nSystemMaxUse={}\n", size))
            ? Result{}
            : wrong(fmt::format("could not write \"{}\"", file));
    }

    // The kernel leaves its last messages in the firmware's variables, for which it gets a parameter with the
    // others; the service moves them to /var/lib/systemd/pstore at the next start. Arch does not enable it.
    auto kernel_crash_logs() -> Result {
        if (!m_settings.save_kernel_crash_logs) {
            return {};
        }
        msg2("kernel crash logs");
        return in_root({"systemctl", "enable", "systemd-pstore.service"}) ? Result{} : wrong("could not enable `systemd-pstore.service`");
    }

    // adds the kernel parameters to the quoted value of a setting in a file
    auto add_parameters(std::string_view setting, const std::string& file) const -> Result {
        const auto parameters = kernel_command_line(m_settings);
        if (parameters.empty()) {
            return {};
        }
        auto conf = TextFile::load(file);
        const std::regex quoted{fmt::format(R"(^({}=)(['"])(.*)\2[[:space:]]*$)", literal(setting))};
        bool added{false};
        for (auto& line : conf.lines) {
            if (std::regex_match(line, quoted)) {
                line  = std::regex_replace(line, quoted, fmt::format("$1$2$3 {}$2", replacement(parameters)));
                added = true;
            }
        }
        if (!added || !conf.save()) {
            return wrong(fmt::format("could not add the kernel parameters to \"{}\"", file));
        }
        return {};
    }

    auto boot_menu() -> Result {
        msg2("boot menu");
        const auto& loader       = m_settings.boot_loader;
        const auto parameters    = kernel_command_line(m_settings);
        const auto& first_kernel = m_settings.kernels.front();
        if (loader == "grub"sv) {
            const auto file = m_root + "/etc/default/grub";
            auto grub       = TextFile::load(file);
            for (auto& line : grub.lines) {
                if (line.starts_with("GRUB_DISTRIBUTOR="sv)) {
                    line = "GRUB_DISTRIBUTOR=\"CachyOS\"";
                }
            }
            if (m_settings.list_other_systems) {
                grub.lines.emplace_back("GRUB_DISABLE_OS_PROBER=false");
                if (!write_file(m_root + "/etc/grub.d/31_other_boot_loaders", kOtherBootLoaders, 0755)) {
                    return wrong("could not write \"/etc/grub.d/31_other_boot_loaders\"");
                }
            }
            // the first kernel named is the one started by default, whichever sorts first
            grub.lines.push_back(fmt::format("GRUB_TOP_LEVEL=\"/boot/vmlinuz-{}\"", first_kernel));
            if (!grub.save()) {
                return wrong("could not write \"/etc/default/grub\"");
            }
            return add_parameters("GRUB_CMDLINE_LINUX_DEFAULT"sv, file);
        }
        if (loader == "systemd-boot"sv) {
            const auto file = m_root + "/etc/sdboot-manage.conf";
            auto conf       = TextFile::load(file);
            if (std::ranges::none_of(conf.lines, [](const std::string& line) { return line.starts_with("LINUX_OPTIONS="sv); })) {
                conf.lines.emplace_back("LINUX_OPTIONS=\"\"");
                if (!conf.save()) {
                    return wrong("could not write \"/etc/sdboot-manage.conf\"");
                }
            }
            if (auto added = add_parameters("LINUX_OPTIONS"sv, file); !added) {
                return added;
            }
            // the first kernel named is the one started by default; the menu's entries are named after the kernels
            auto menu = TextFile::load(m_root + "/boot/loader/loader.conf");
            const std::regex chosen{"^default[[:space:]].*"};
            std::erase_if(menu.lines, [&](const std::string& line) { return std::regex_match(line, chosen); });
            menu.lines.push_back(fmt::format("default {}.conf", first_kernel));
            return menu.save() ? Result{} : wrong("could not write \"/boot/loader/loader.conf\"");
        }
        if (loader == "refind"sv) {
            if (!parameters.empty()) {
                // each line is a name and the parameters of that way to start
                auto ways = TextFile::load(m_root + "/boot/refind_linux.conf");
                const std::regex way{R"re(^("[^"]*"[[:space:]]+"[^"]*)")re"};
                bool added{false};
                for (auto& line : ways.lines) {
                    if (std::regex_search(line, way)) {
                        line  = std::regex_replace(line, way, fmt::format("$1 {}\"", replacement(parameters)), std::regex_constants::format_first_only);
                        added = true;
                    }
                }
                if (!added || !ways.save()) {
                    return wrong("could not add the kernel parameters to \"/boot/refind_linux.conf\"");
                }
            }
            // The theme CachyOS gives rEFInd is set up by its package's install script, which does not find the EFI
            // system partition from inside the installer and is not run there: what it does.
            const auto theme  = m_root + "/usr/share/refind/themes/nord";
            const auto refind = m_root + "/boot/EFI/refind";
            auto conf         = TextFile::load(refind + "/refind.conf");
            // rEFInd lists every boot loader it finds in the partition and starts the first, which is Windows's
            // where there is one: it is to start CachyOS. Of several kernels it starts the one whose file is the
            // newest.
            const std::regex selection{"^default_selection[[:space:]].*"};
            std::erase_if(conf.lines, [&](const std::string& line) { return std::regex_match(line, selection); });
            conf.lines.emplace_back("default_selection \"vmlinuz-linux-cachyos\"");
            std::error_code failed{};
            const bool themed = std::ranges::any_of(conf.lines, [](const std::string& line) { return line.starts_with("include themes/nord/theme.conf"sv); });
            if (fs::is_directory(theme, failed) && !themed) {
                fs::create_directories(refind + "/themes/nord/icons", failed);
                const auto overwrite = fs::copy_options::overwrite_existing;
                fs::copy_file(theme + "/theme.conf", refind + "/themes/nord/theme.conf", overwrite, failed);
                for (const auto& name : names_in(theme, ".png"sv)) {
                    fs::copy_file(fmt::format("{}/{}.png", theme, name), fmt::format("{}/themes/nord/{}.png", refind, name), overwrite, failed);
                }
                for (const auto& name : names_in(theme + "/icons", ".png"sv)) {
                    fs::copy_file(fmt::format("{}/icons/{}.png", theme, name), fmt::format("{}/themes/nord/icons/{}.png", refind, name), overwrite, failed);
                }
                for (auto& line : conf.lines) {
                    if (line.starts_with("include"sv)) {
                        line.insert(0, "#");
                    }
                }
                conf.lines.insert(conf.lines.end(), {"", "#Nord theme", "include themes/nord/theme.conf"});
            }
            return conf.save() ? Result{} : wrong("could not write rEFInd's \"refind.conf\"");
        }
        // Limine
        auto conf = TextFile::load(m_root + "/etc/default/limine");
        if (!parameters.empty()) {
            conf.lines.push_back(fmt::format("KERNEL_CMDLINE[default]+=\" {}\"", parameters));
        }
        // the first kernel named is the one started by default
        std::erase_if(conf.lines, [](const std::string& line) { return line.starts_with("BOOT_ORDER="sv); });
        conf.lines.push_back(fmt::format("BOOT_ORDER=\"{}, *, *fallback, Snapshots\"", first_kernel));
        // The installer told Limine to leave the firmware's boot entries alone from now on. That stays so only where
        // no entry is wanted; elsewhere a later update of Limine may add a missing entry, and moves it to the front
        // only where the entry was asked to be first.
        if (m_settings.boot_entry != "none"sv) {
            std::erase(conf.lines, "SKIP_UEFI=yes"s);
            if (m_settings.boot_entry == "last"sv) {
                conf.lines.emplace_back("UEFI_BOOT_ORDER=keep");
            }
        }
        return conf.save() ? Result{} : wrong("could not write \"/etc/default/limine\"");
    }

    auto file_systems() -> Result {
        msg2("file systems");
        auto fstab = TextFile::load(m_root + "/etc/fstab");
        // the installer writes down the swap of the system it runs on
        std::erase_if(fstab.lines, [](const std::string& line) {
            const auto words = words_of(line);
            return !line.starts_with('#') && words.size() >= 3 && std::ranges::find(words.begin() + 1, words.end(), "swap"s) != words.end();
        });
        // `genfstab` writes what the kernel makes of the options, and the install mounts with some of them alone
        const auto options_of = [&](std::string_view mount, const std::string& options) {
            for (auto& line : fstab.lines) {
                if (const auto words = words_of(line); words.size() == 6 && !words[0].starts_with('#') && words[1] == mount) {
                    line = fmt::format("{}\t{}\t{}\t{}\t{} {}", words[0], words[1], words[2], options, words[4], words[5]);
                    return true;
                }
            }
            return false;
        };
        if (const auto& options = m_settings.root_mount_options; !options.empty()) {
            auto mounts = subvolumes_of(m_settings);
            if (mounts.empty()) {
                mounts.push_back({.name = {}, .mount = "/"});
            }
            for (const auto& [name, mount] : mounts) {
                if (!options_of(mount, name.empty() ? options : fmt::format("subvol=/{},{}", name, options))) {
                    return wrong(fmt::format("\"/etc/fstab\" has no line for \"{}\"", mount));
                }
            }
        }
        if (auto added = formatted_partitions(fstab, options_of); !added) {
            return added;
        }
        if (!m_settings.fstab.empty()) {
            std::error_code failed{};
            for (const auto entry : lines_of(m_settings.fstab)) {
                const auto words = words_of(entry);
                if (words.size() < 2 || !words[1].starts_with('/')) {
                    continue;
                }
                // an entry of ours takes the place of the installer's for the same directory
                std::erase_if(fstab.lines, [&](const std::string& line) {
                    const auto theirs = words_of(line);
                    return theirs.size() >= 2 && !theirs[0].starts_with('#') && theirs[1] == words[1];
                });
                fs::create_directories(m_root + words[1], failed);
            }
            for (const auto entry : lines_of(m_settings.fstab)) {
                fstab.lines.emplace_back(entry);
            }
        }
        return fstab.save() ? Result{} : wrong("could not write \"/etc/fstab\"");
    }

    // the options of the partitions that were formatted besides the root partition, and the swap among them
    template <typename OptionsOf>
    auto formatted_partitions(TextFile& fstab, const OptionsOf& options_of) const -> Result {
        int encrypted{0};
        for (std::size_t i = 0; i < m_settings.partitions_to_format.size(); ++i) {
            const auto& entry     = m_settings.partitions_to_format[i];
            const auto& formatted = m_prepared.target.also_formatted[i];
            if (!entry.is_swap()) {
                if (!entry.mount_options.empty() && !options_of(entry.mount, entry.mount_options)) {
                    return wrong(fmt::format("\"/etc/fstab\" has no line for \"{}\"", entry.mount));
                }
            } else if (entry.file_system == "encrypted-swap"sv) {
                const auto name = ++encrypted == 1 ? "swap"s : fmt::format("swap{}", encrypted);
                auto crypttab   = TextFile::load(m_root + "/etc/crypttab");
                crypttab.lines.push_back(fmt::format("{}\tPARTUUID={}\t/dev/urandom\tswap,cipher=aes-xts-plain64,size=512", name, formatted.partuuid));
                if (formatted.partuuid.empty() || !crypttab.save()) {
                    return wrong("could not write \"/etc/crypttab\"");
                }
                fstab.lines.push_back(fmt::format("/dev/mapper/{}\tnone\tswap\tdefaults\t0 0", name));
            } else {
                const auto uuid = run({"blkid", "-p", "-s", "UUID", "-o", "value", formatted.device}, {.quiet = true}).output;
                if (uuid.empty()) {
                    return wrong(fmt::format("could not read the UUID of the swap on \"{}\"", formatted.device));
                }
                fstab.lines.push_back(fmt::format("UUID={}\tnone\tswap\tdefaults\t0 0", uuid));
            }
        }
        return {};
    }

    // the initial ramdisks again, with the keymap and whatever `fstab` changed, and the boot menu from the
    // settings above
    auto rebuild() -> Result {
        const auto& loader = m_settings.boot_loader;
        bool rebuilt{};
        if (loader == "limine"sv) {
            rebuilt = in_root({"limine-mkinitcpio"});
        } else {
            rebuilt = in_root({"mkinitcpio", "-P"});
            if (loader == "grub"sv) {
                rebuilt = rebuilt && in_root({"grub-mkconfig", "-o", "/boot/grub/grub.cfg"});
            } else if (loader == "systemd-boot"sv) {
                rebuilt = rebuilt && in_root({"sdboot-manage", "gen"});
            }
        }
        return rebuilt ? Result{} : wrong("could not build the initial ramdisks and the boot menu again");
    }

    // until here pacman takes the packages from this disk
    auto servers() -> Result {
        return give_servers(m_shared, m_root) ? Result{} : wrong("could not write pacman's configuration and its servers");
    }

    // last: they find the system as it will be
    auto scripts() -> Result {
        return run_scripts(m_settings, "end"sv, m_shared, m_root);
    }

    const Prepared& m_prepared;
    const Settings& m_settings;
    std::string m_shared;
    std::string m_root;
};

}  // namespace

auto post_install(const Prepared& prepared, const std::string& shared, const std::string& root) noexcept -> Result {
    msg("Setting up the installed system");
    try {
        return Setup{prepared, shared, root}.all();
    } catch (const std::exception& problem) {
        return wrong(fmt::format("setting up the installed system failed: {}", problem.what()));
    }
}

}  // namespace headless
