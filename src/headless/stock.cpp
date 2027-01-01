// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/stock.hpp"
#include "headless/downloads.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/packages.hpp"
#include "headless/run.hpp"
#include "headless/signals.hpp"

#include "gucc/package_list.hpp"
#include "gucc/repos.hpp"

#include <sys/mount.h>  // for mount
#include <sys/stat.h>   // for chmod

#include <algorithm>     // for find, sort
#include <array>         // for array
#include <cerrno>        // for errno
#include <chrono>        // for seconds
#include <cstring>       // for strerror
#include <filesystem>    // for copy_file, create_directories, directory_iterator, space
#include <iterator>      // for back_inserter
#include <set>           // for set
#include <system_error>  // for error_code
#include <thread>        // for sleep_for
#include <utility>       // for move

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <toml++/toml.hpp>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

constexpr auto kInstallerListsUrl = "https://raw.githubusercontent.com/CachyOS/New-Cli-Installer/master/net-profiles.toml"sv;
constexpr auto kPackageGroupsUrl = "https://raw.githubusercontent.com/CachyOS/cachyos-calamares/cachyos/src/modules/netinstall/netinstall.yaml"sv;

// the lists of servers pacman's configuration includes, on CachyOS and in the system that is installed
constexpr std::array kMirrorlists{"mirrorlist"sv, "cachyos-mirrorlist"sv, "cachyos-v3-mirrorlist"sv, "cachyos-v4-mirrorlist"sv};

constexpr int kAttempts = 3;
constexpr std::chrono::seconds kBetweenAttempts{20};

// what may be left over on the disk of the download directory besides the packages
constexpr std::uintmax_t kSpare = 256ULL << 20;

auto join(const std::vector<std::string>& names) noexcept -> std::string {
    std::string text{};
    for (const auto& name : names) {
        text += text.empty() ? "" : " ";
        text += name;
    }
    return text;
}

auto mib(std::uint64_t bytes) noexcept -> std::string {
    return fmt::format("{} MiB", (bytes + (1ULL << 20) - 1) >> 20);
}

auto copy_to(const std::string& from, const std::string& to) noexcept -> bool {
    std::error_code failed{};
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, failed);
    // the file systems of USB drives give every file the same mode
    return !failed && ::chmod(to.c_str(), 0644) == 0;
}

auto cover(const std::string& with, const std::string& what) noexcept -> bool {
    return ::mount(with.c_str(), what.c_str(), nullptr, MS_BIND, nullptr) == 0;
}

// waits before another attempt; false when the program was asked to end meanwhile
auto wait_a_little() noexcept -> bool {
    for (auto left = kBetweenAttempts; left.count() > 0 && interrupted() == 0; --left) {
        std::this_thread::sleep_for(std::chrono::seconds{1});
    }
    return interrupted() == 0;
}

auto download_text(std::string_view address) noexcept -> std::expected<std::string, std::string> {
    std::string problem{};
    for (int attempt = 1; attempt <= kAttempts && (attempt == 1 || wait_a_little()); ++attempt) {
        auto answer = cpr::Get(cpr::Url{std::string{address}}, cpr::Timeout{std::chrono::seconds{60}});
        if (answer.status_code == 200 && !answer.text.empty()) {
            return std::move(answer.text);
        }
        problem = answer.status_code == 0 ? answer.error.message : fmt::format("HTTP status {}", answer.status_code);
        // the server has no such file; 408 and 429 ask for patience
        if (answer.status_code >= 400 && answer.status_code < 500 && answer.status_code != 408 && answer.status_code != 429) {
            break;
        }
    }
    return std::unexpected(fmt::format("could not download {}: {}", address, problem));
}

// Runs chwd as the installer does in the new system, with a pacman that writes down what it is asked to install and
// changes nothing. chwd's profiles look at the kernels, at pacman's records and at the hardware, and write files:
// all of that happens over the environment's own files, in mounts that are gone with the script.
//   sh <SCRIPT> <WORK> <ROOT> <KERNEL>...
constexpr auto kAskChwd = R"(set -eu
work=$1
root=$2
shift 2
mkdir -p "$work"
mount -t tmpfs -o mode=755 tmpfs "$work"
for tree in etc usr; do
  mkdir -p "$work/$tree/upper" "$work/$tree/work"
  mount -t overlay -o "lowerdir=/$tree,upperdir=$work/$tree/upper,workdir=$work/$tree/work" overlay "/$tree"
done
mkdir -p /usr/lib/modules /var/lib/chwd/local /etc/mkinitcpio.conf.d
mount -t tmpfs tmpfs /usr/lib/modules
mount -t tmpfs tmpfs /var/lib/chwd/local
mkdir /var/lib/chwd/local/pci /var/lib/chwd/local/usb
for kernel; do
  mkdir "/usr/lib/modules/$kernel"
  echo "$kernel" > "/usr/lib/modules/$kernel/pkgbase"
done
cp /usr/bin/pacman "$work/pacman"
: > "$work/asked"
cat > "$work/recorder" << END
#!/bin/sh
case \$1 in
  -Q*) exec "$work/pacman" --root "$root" "\$@" ;;
esac
printf '%s ' "\$@" >> "$work/asked"
echo >> "$work/asked"
END
chmod 755 "$work/recorder"
mount --bind "$work/recorder" /usr/bin/pacman
mount --bind /usr/bin/true /usr/bin/systemctl
# what the scripts of some profiles call after the installation, which has not happened
for tool in mkinitcpio grub-mkconfig; do
  rm -f "/usr/bin/$tool"
  echo '#!/bin/sh' > "/usr/bin/$tool"
  chmod 755 "/usr/bin/$tool"
done
chwd -a -f >&2
cat "$work/asked"
)"sv;

}  // namespace

auto servers_in(std::string_view text) noexcept -> std::map<std::string, std::vector<std::string>> {
    std::map<std::string, std::vector<std::string>> servers{};
    for (const auto line : lines_of(text)) {
        if (const auto tab = line.find('\t'); tab != std::string_view::npos && tab != 0 && tab + 1 < line.size()) {
            auto& known = servers[std::string{line.substr(0, tab)}];
            if (std::string server{line.substr(tab + 1)}; std::ranges::find(known, server) == known.end()) {
                known.push_back(std::move(server));
            }
        }
    }
    return servers;
}

auto packages_asked_for(std::string_view asked) noexcept -> std::vector<std::string> {
    // the options chwd gives with a value of their own
    constexpr std::array kWithValue{"--cachedir"sv, "-r"sv, "--config"sv};
    std::vector<std::string> packages{};
    for (const auto line : lines_of(asked)) {
        std::vector<std::string> named{};
        bool install{false};
        bool value{false};
        for (auto& word : words_of(line)) {
            if (value) {
                value = false;
            } else if (word.starts_with('-')) {
                value   = std::ranges::find(kWithValue, word) != kWithValue.end();
                install = install || word.starts_with("-S"sv);
            } else {
                named.push_back(std::move(word));
            }
        }
        for (auto& package : named) {
            if (install && std::ranges::find(packages, package) == packages.end()) {
                packages.push_back(std::move(package));
            }
        }
    }
    return packages;
}

auto driver_packages(std::string_view profiles, const std::vector<std::string>& kernels,
    const std::function<bool(const std::string&)>& is_package) noexcept -> std::vector<std::vector<std::string>> {
    std::vector<std::vector<std::string>> all{};
    const auto text_of = [](const toml::table& own, const toml::table* parent, std::string_view key) {
        auto text = own[key].value<std::string>();
        return text ? *text : parent != nullptr ? (*parent)[key].value_or(""s) : ""s;
    };
    const auto take = [&](const toml::table& own, const toml::table* parent) {
        auto packages = words_of(text_of(own, parent, "packages"sv));
        auto script   = text_of(own, parent, "conditional_packages"sv);
        std::ranges::replace_if(script, [](char ch) { return "\"'()=;|"sv.contains(ch); }, ' ');
        for (const auto& word : words_of(script)) {
            constexpr auto kernel_named = "${kernel}"sv;
            const auto at               = word.find(kernel_named);
            for (const auto& kernel : at == std::string::npos ? std::vector<std::string>{""} : kernels) {
                auto name = word;
                if (at != std::string::npos) {
                    name.replace(at, kernel_named.size(), kernel);
                }
                if (std::ranges::find(packages, name) == packages.end() && is_package(name)) {
                    packages.push_back(std::move(name));
                }
            }
        }
        if (!packages.empty()) {
            all.push_back(std::move(packages));
        }
    };
    try {
        const auto parsed = toml::parse(profiles);
        for (const auto& [name, value] : parsed) {
            const auto* profile = value.as_table();
            if (profile == nullptr || (*profile)["ai_sdk"].value_or(false)) {
                continue;
            }
            take(*profile, nullptr);
            for (const auto& [below, nested] : *profile) {
                if (const auto* special = nested.as_table(); special != nullptr) {
                    take(*special, profile);
                }
            }
        }
    } catch (const std::exception&) {
        all.clear();
    }
    return all;
}

auto files_in_database(std::string_view descriptions) noexcept -> std::vector<std::string> {
    std::vector<std::string> files{};
    bool next{false};
    for (const auto line : lines_of(descriptions)) {
        if (next && !line.empty()) {
            files.emplace_back(line);
        }
        next = line == "%FILENAME%"sv;
    }
    return files;
}

auto boot_loader_packages(const Settings& settings) noexcept -> std::vector<std::string> {
    const bool btrfs = settings.root_file_system == "btrfs"sv;
    if (settings.boot_loader == "grub"sv) {
        std::vector<std::string> packages{"grub", "efibootmgr", "dosfstools"};
        if (btrfs) {
            packages.emplace_back("grub-btrfs");
        }
        if (settings.root_file_system != "zfs"sv) {
            packages.emplace_back("grub-hook");
        }
        return packages;
    }
    if (settings.boot_loader == "systemd-boot"sv) {
        return {"systemd-boot-manager"};
    }
    if (settings.boot_loader == "refind"sv) {
        return {"refind-theme-nord"};
    }
    std::vector<std::string> packages{"limine-mkinitcpio-hook"};
    if (btrfs) {
        packages.insert(packages.end(), {"cachyos-snapper-support", "limine-snapper-sync"});
    }
    return packages;
}

auto installs_recovery(const Settings& settings) noexcept -> bool {
    return !desktop_names(settings).empty() && std::ranges::find(settings.excluded_packages, kRecovery) == settings.excluded_packages.end();
}

auto desktop_names(const Settings& settings) noexcept -> std::string {
    // The installer has a list of its own for most desktops; MangoWM gets all its packages from the graphical
    // installer's group.
    const auto& desktops = settings.desktops;
    if (desktops.size() == 1 && (desktops.front() == "none"sv || desktops.front() == "mangowm"sv)) {
        return {};
    }
    return join(desktops);
}

auto use_repositories_on_disk(const std::string& shared) noexcept -> std::expected<void, std::string> {
    std::error_code failed{};
    for (const auto name : kMirrorlists) {
        const auto list = fmt::format("/etc/pacman.d/{}", name);
        if (fs::exists(list, failed) && !cover(shared + "/mirrorlist", list)) {
            return std::unexpected(fmt::format("could not put this disk's repositories in place of \"{}\": {}", list, std::strerror(errno)));
        }
    }
    constexpr auto kept = "/var/cache/pacman/pkg"sv;
    fs::create_directories(kept, failed);
    if (!cover(fmt::format("{}{}", shared, kPackages), std::string{kept})) {
        return std::unexpected(fmt::format("could not put the downloaded packages at \"{}\": {}", kept, std::strerror(errno)));
    }
    return {};
}

auto give_servers(const std::string& shared, const std::string& root) noexcept -> bool {
    std::error_code failed{};
    for (const auto name : kMirrorlists) {
        const auto list = fmt::format("{}{}/index/{}", shared, kDownloads, name);
        if (const auto to = fmt::format("{}/etc/pacman.d/{}", root, name); fs::exists(list, failed) && fs::exists(to, failed) && !copy_to(list, to)) {
            return false;
        }
    }
    // where the packages were downloaded for any computer, their repositories were not those for this processor
    const auto own = shared + "/own-pacman.conf";
    if (!gucc::repos::create_target_pacman_config("/etc/pacman.conf"sv, own)) {
        return false;
    }
    return read_file(own) == read_file(fmt::format("{}{}", shared, kTargetConfiguration)) || copy_to(own, root + "/etc/pacman.conf");
}

Stock::Stock(const std::string& shared, bool online, bool any_computer) noexcept
  : m_shared{shared}, m_directory{fmt::format("{}{}", shared, kDownloads)}, m_index{m_directory + "/index"}, m_online{online}, m_any_computer{any_computer} {
    std::error_code failed{};
    for (const auto part : {kPackages, kRepositories}) {
        fs::create_directories(fmt::format("{}{}", shared, part), failed);
    }
    fs::create_directories(m_directory + "/packages", failed);
    // pacman reads repositories as a user of its own, who may pass through here and not look around
    static_cast<void>(::chmod(shared.c_str(), 0711));
}

auto Stock::configure_target() const noexcept -> std::expected<std::string, std::string> {
    auto path = fmt::format("{}{}", m_shared, kTargetConfiguration);
    // CachyOS has repositories of its own for some processors
    bool written = gucc::repos::create_target_pacman_config("/etc/pacman.conf"sv, path).has_value();
    bool known{!m_any_computer};
    if (written && known && !m_servers.empty()) {
        for (const auto& repository : words_of(run({"pacman-conf", "--config", path, "--repo-list"}).output)) {
            known = known && m_servers.contains(repository);
        }
    }
    if (!known) {
        written = copy_to("/etc/pacman.conf", path);
    }
    if (!written) {
        return std::unexpected("could not write pacman's configuration for the new system"s);
    }
    return path;
}

auto Stock::renew_index() noexcept -> std::expected<void, std::string> {
    const auto fresh = m_directory + "/index.new";
    std::error_code failed{};
    fs::remove_all(fresh, failed);
    fs::create_directories(fresh, failed);

    msg2("ranking the download servers");
    if (!run({"pacman", "-Sy", "--noconfirm", "--needed", "cachyos-rate-mirrors", "rate-mirrors"}, {.quiet = true}).ok()
        || !run({"cachyos-rate-mirrors"}, {.quiet = true}).ok()) {
        if (interrupted() != 0) {
            return std::unexpected("the download was stopped"s);
        }
        warning("could not rank the download servers: they are used in the order CachyOS lists them");
    }

    msg2("downloading the lists of packages");
    const auto target = configure_target();
    if (!target) {
        return std::unexpected(target.error());
    }
    const auto databases = m_shared + "/databases";
    fs::create_directories(databases, failed);
    std::string servers{};
    // the environment may have other repositories than the new system, which gets those made for this processor
    for (const auto& configuration : {"/etc/pacman.conf"s, *target}) {
        for (int attempt = 1; !run({"pacman", "--config", configuration, "--dbpath", databases, "--noconfirm", "-Sy"}, {.quiet = attempt < kAttempts}).ok(); ++attempt) {
            if (attempt == kAttempts || !wait_a_little()) {
                return std::unexpected("could not download the lists of packages"s);
            }
        }
        for (const auto& repository : words_of(run({"pacman-conf", "--config", configuration, "--repo-list"}).output)) {
            for (const auto& server : words_of(run({"pacman-conf", "--config", configuration, "--repo", repository, "Server"}).output)) {
                servers += fmt::format("{}\t{}\n", repository, server);
            }
        }
    }
    for (const auto& entry : fs::directory_iterator{databases + "/sync", failed}) {
        if (entry.is_regular_file(failed) && !copy_to(entry.path().string(), fmt::format("{}/{}", fresh, entry.path().filename().string()))) {
            return std::unexpected(fmt::format("could not write to \"{}\"", fresh));
        }
    }
    fs::remove_all(databases, failed);
    for (const auto name : kMirrorlists) {
        const auto list = fmt::format("/etc/pacman.d/{}", name);
        if (fs::exists(list, failed) && !copy_to(list, fmt::format("{}/{}", fresh, name))) {
            return std::unexpected(fmt::format("could not write to \"{}\"", fresh));
        }
    }
    for (const auto& [name, address] : std::array{std::pair{kInstallerLists, kInstallerListsUrl}, std::pair{kPackageGroups, kPackageGroupsUrl}}) {
        const auto text = download_text(address);
        if (!text) {
            return std::unexpected(text.error());
        }
        if (!write_file(fmt::format("{}/{}", fresh, name), *text)) {
            return std::unexpected(fmt::format("could not write to \"{}\"", fresh));
        }
    }
    // the last one: with it the index is whole
    if (!write_file(fresh + "/servers.tsv", servers)) {
        return std::unexpected(fmt::format("could not write to \"{}\"", fresh));
    }
    m_index = fresh;
    return {};
}

auto Stock::renewed() const noexcept -> bool {
    return !read_file(m_directory + "/index.new/servers.tsv").empty();
}

auto Stock::open() noexcept -> std::expected<void, std::string> {
    // one that was downloaded before the preparation was interrupted
    if (m_online && renewed()) {
        m_index = m_directory + "/index.new";
    }
    m_servers = servers_in(read_file(m_index + "/servers.tsv"));
    if (m_servers.empty()) {
        return std::unexpected("the download directory does not hold what an install needs"s);
    }
    const auto repositories = fmt::format("{}{}", m_shared, kRepositories);
    std::error_code failed{};
    for (const auto& [repository, servers] : m_servers) {
        const auto directory = fmt::format("{}/{}", repositories, repository);
        fs::create_directories(directory, failed);
        const auto database = fmt::format("{}/{}.db", m_index, repository);
        if (!copy_to(database, fmt::format("{}/{}.db", directory, repository))) {
            return std::unexpected(fmt::format("the download directory lacks the list of the package repository \"{}\"", repository));
        }
        if (fs::exists(database + ".sig", failed) && !copy_to(database + ".sig", fmt::format("{}/{}.db.sig", directory, repository))) {
            return std::unexpected(fmt::format("could not write to \"{}\"", directory));
        }
    }
    if (!write_file(m_shared + "/mirrorlist", fmt::format("Server = file://{}/$repo\n", repositories))) {
        return std::unexpected(fmt::format("could not write \"{}/mirrorlist\"", m_shared));
    }
    if (auto used = use_repositories_on_disk(m_shared); !used) {
        return used;
    }
    for (const auto& repository : words_of(run({"pacman-conf", "--repo-list"}).output)) {
        const auto servers = run({"pacman-conf", "--repo", repository, "Server"}).output;
        if (!servers.starts_with("file://"sv)) {
            return std::unexpected(fmt::format("the package repository \"{}\" of \"/etc/pacman.conf\" is not one of CachyOS's", repository));
        }
    }
    show_packages();
    if (!run({"pacman", "--noconfirm", "-Sy"}, {.quiet = false}).ok()) {
        return std::unexpected("pacman could not read the downloaded lists of packages"s);
    }
    return {};
}

auto Stock::package_lists(const Settings& settings) const noexcept -> std::expected<std::string, std::string> {
    const auto& wanted = settings.package_lists;
    if (!is_address(wanted)) {
        return wanted.empty() ? read_file(fmt::format("{}/{}", m_index, kInstallerLists)) : settings.package_lists_content;
    }
    // with the address they came from, for an install from this directory with other settings
    const auto kept = m_index + "/package-lists.toml";
    const auto from = m_index + "/package-lists.address";
    if (read_file(from) == wanted) {
        return read_file(kept);
    }
    if (!m_online) {
        return std::unexpected(fmt::format("`package_lists`: the download directory does not hold {}: download again with these settings", wanted));
    }
    const auto text = download_text(wanted);
    if (!text) {
        return std::unexpected(fmt::format("`package_lists`: {}", text.error()));
    }
    if (!write_file(kept, *text) || !write_file(from, wanted)) {
        return std::unexpected(fmt::format("could not write to \"{}\"", m_index));
    }
    return *text;
}

auto Stock::remove_damaged() const noexcept -> bool {
    // pacman takes a damaged package out of its cache, where only a link to it is
    std::vector<fs::path> damaged{};
    std::error_code failed{};
    for (const auto& entry : fs::directory_iterator{m_directory + "/packages", failed}) {
        const auto kept = entry.path().filename().string();
        if ((kept.ends_with(".zst"sv) || kept.ends_with(".xz"sv))
            && !fs::is_symlink(fmt::format("{}{}/{}", m_shared, kPackages, real_name(kept)), failed)) {
            damaged.push_back(entry.path());
        }
    }
    for (const auto& file : damaged) {
        warning(fmt::format("\"packages/{}\" of the download directory is damaged, and deleted", file.filename().string()));
        fs::remove(file, failed);
    }
    return !damaged.empty();
}

void Stock::show_packages() const noexcept {
    std::error_code failed{};
    for (const auto& entry : fs::directory_iterator{m_directory + "/packages", failed}) {
        const auto kept = entry.path().filename().string();
        if (kept.ends_with(".zst"sv) || kept.ends_with(".xz"sv) || kept.ends_with(".sig"sv)) {
            fs::create_symlink(entry.path(), fmt::format("{}{}/{}", m_shared, kPackages, real_name(kept)), failed);
        }
    }
}

auto Stock::obtain(const std::vector<std::string>& arguments, bool strict) noexcept -> std::expected<void, std::string> {
    const auto downloads = needed(arguments, strict);
    return downloads ? bring(*downloads) : std::expected<void, std::string>{std::unexpected(downloads.error())};
}

auto Stock::needed(const std::vector<std::string>& arguments, bool strict) const noexcept -> std::expected<std::vector<Download>, std::string> {
    std::vector<std::string> command{"pacman", "--noconfirm", "--cachedir", fmt::format("{}{}", m_shared, kPackages), "--print-format", std::string{kPackageFormat}};
    command.insert(command.end(), arguments.begin(), arguments.end());
    // its warnings are of packages that are installed already, which is what `--needed` is for
    const auto printed = run(command, {.quiet = true});
    if (!printed.ok()) {
        if (strict) {
            // once more, to show what it has to say
            static_cast<void>(run(command));
        }
        return strict ? std::expected<std::vector<Download>, std::string>{std::unexpected("pacman could not work out which packages are needed"s)}
                      : std::expected<std::vector<Download>, std::string>{};
    }
    return listed_packages(printed.output, [this](const std::string& repository) {
        const auto found = m_servers.find(repository);
        return found == m_servers.end() ? std::vector<std::string>{} : found->second;
    });
}

auto Stock::bring(const std::vector<Download>& downloads) noexcept -> std::expected<void, std::string> {
    const auto directory = m_directory + "/packages";
    // pacman downloads a package again that has no signature beside it, also when it knows the signature already
    for (const auto& download : downloads) {
        if (!download.signature.empty() && !write_file(fmt::format("{}{}/{}.sig", m_shared, kPackages, download.name), from_base64(download.signature))) {
            return std::unexpected(fmt::format("could not write to \"{}{}\"", m_shared, kPackages));
        }
    }
    const auto missing = missing_from(directory, downloads);
    if (missing.empty()) {
        return {};
    }
    if (!m_online) {
        return std::unexpected(fmt::format("the download directory lacks {} of the packages, \"{}\" among them: download them again with these settings, "
                                           "for a computer other than the one that downloads with `--any-computer`",
            missing.size(), missing.front().name));
    }
    std::error_code failed{};
    const auto bytes = bytes_of(missing);
    if (const auto space = fs::space(directory, failed); !failed && space.available < bytes + kSpare) {
        return std::unexpected(fmt::format("the download directory's disk has {} free, and {} are to be downloaded: name another place with `--download-dir <DIR>`",
            mib(space.available), mib(bytes)));
    }
    msg2(fmt::format("downloading {} packages{}", missing.size(), bytes == 0 ? ""s : fmt::format(" ({})", mib(bytes))));
    for (int attempt = 1;; ++attempt) {
        const auto fetched = fetch(downloads, directory, m_directory + "/state");
        if (fetched) {
            break;
        }
        if (attempt == kAttempts || interrupted() != 0) {
            return fetched;
        }
        warning(fmt::format("{}: trying again", fetched.error()));
        if (!wait_a_little()) {
            return fetched;
        }
    }
    show_packages();
    return {};
}

auto Stock::rehearse(const Settings& settings) noexcept -> std::expected<void, std::string> {
    const auto target = configure_target();
    if (!target) {
        return std::unexpected(target.error());
    }
    const auto root = m_shared + "/rehearsal";
    std::error_code failed{};
    fs::remove_all(root, failed);
    fs::create_directories(root + "/var/lib/pacman", failed);
    fs::create_directories(root + "/var/log", failed);
    struct Remove {
        const std::string& directory;
        ~Remove() {
            std::error_code ignored{};
            fs::remove_all(directory, ignored);
        }
    } const at_end{root};

    const std::vector<std::string> pacman{"--root", root, "--config", *target};
    if (!run({"pacman", "--root", root, "--config", *target, "--noconfirm", "-Sy"}).ok()) {
        return std::unexpected("pacman could not read the downloaded lists of packages"s);
    }

    const gucc::package::NetProfileInfo lists{.net_profs_url = fmt::format("file://{}/net-profiles.toml", m_shared), .net_profs_fallback_url = {}, .net_profs_user_path = {}};
    const auto base = gucc::package::get_pkglist_base(join(settings.kernels), settings.root_file_system, false, lists);
    if (!base) {
        return std::unexpected("could not read the installer's lists of packages"s);
    }
    std::vector<std::string> others{};
    std::ranges::copy_if(*base, std::back_inserter(others), [](const std::string& package) { return package != "base"sv; });
    std::vector<std::string> desktop{};
    if (const auto names = desktop_names(settings); !names.empty()) {
        auto packages = gucc::package::get_pkglist_desktop(names, lists);
        if (!packages) {
            return std::unexpected("could not read the installer's lists of packages"s);
        }
        desktop = std::move(*packages);
    }
    std::vector<std::string> shell{};
    for (const auto name : {"zsh"sv, "fish"sv}) {
        if (settings.user_shell.ends_with(name)) {
            shell.push_back(fmt::format("cachyos-{}-config", name));
        }
    }
    auto boot_loader = boot_loader_packages(settings);
    if (installs_recovery(settings)) {
        boot_loader.emplace_back(kRecovery);
    }

    // most of the packages at once, so that many files are under way together
    auto together = pacman;
    together.insert(together.end(), {"-Sp", "--needed", "base"});
    for (const auto* packages : std::array<const std::vector<std::string>*, 4>{&others, &desktop, &shell, &boot_loader}) {
        together.insert(together.end(), packages->begin(), packages->end());
    }
    if (auto obtained = obtain(together, false); !obtained) {
        return obtained;
    }

    // then in the order of the install, whose later steps find the packages of the earlier ones installed
    const auto install = [&](const std::vector<std::string>& packages) -> std::expected<void, std::string> {
        if (packages.empty()) {
            return {};
        }
        auto asked = pacman;
        asked.insert(asked.end(), {"-Sp", "--needed"});
        asked.insert(asked.end(), packages.begin(), packages.end());
        if (auto obtained = obtain(asked); !obtained) {
            return obtained;
        }
        std::vector<std::string> command{"pacman", "--noconfirm", "--cachedir", fmt::format("{}{}", m_shared, kPackages)};
        command.insert(command.end(), pacman.begin(), pacman.end());
        command.insert(command.end(), {"-S", "--needed", "--dbonly"});
        command.insert(command.end(), packages.begin(), packages.end());
        // its warnings are of packages that are installed already; when it fails, a second run shows what it has to say
        bool done = run(command, {.quiet = true}).ok();
        if (!done && interrupted() == 0) {
            if (remove_damaged()) {
                if (auto obtained = obtain(asked); !obtained) {
                    return obtained;
                }
            }
            done = run(command).ok();
        }
        if (!done) {
            return std::unexpected(interrupted() != 0 ? "the rehearsal of the install was stopped"s
                                                      : "pacman could not install the packages together: it says why above"s);
        }
        return {};
    };
    msg2("rehearsing the installation of the packages");
    if (auto done = install({"base"}); !done) {
        return done;
    }
    if (auto done = install(others); !done) {
        return done;
    }
    if (m_any_computer) {
        if (auto taken = obtain_for_any(settings, *target, root, {&desktop, &shell, &boot_loader}); !taken) {
            return taken;
        }
        for (const auto& packages : {desktop, shell, boot_loader}) {
            if (auto done = install(packages); !done) {
                return done;
            }
        }
        return {};
    }
    std::vector<std::string> drivers{};
    if (settings.install_drivers) {
        const auto script = m_shared + "/ask-chwd";
        if (!write_file(script, kAskChwd)) {
            return std::unexpected(fmt::format("could not write \"{}\"", script));
        }
        std::vector<std::string> ask{"unshare", "--mount", "sh", script, m_shared + "/chwd", root};
        ask.insert(ask.end(), settings.kernels.begin(), settings.kernels.end());
        const auto asked = run(ask);
        if (!asked.ok()) {
            return std::unexpected("could not work out the drivers this computer needs"s);
        }
        drivers = packages_asked_for(asked.output);
    }
    for (const auto& packages : {drivers, desktop, shell, boot_loader}) {
        if (auto done = install(packages); !done) {
            return done;
        }
    }
    return {};
}

auto Stock::obtain_for_any(const Settings& settings, const std::string& configuration, const std::string& root,
    const std::vector<const std::vector<std::string>*>& later) noexcept -> std::expected<void, std::string> {
    std::set<std::string> known{};
    for (auto& name : words_of(run({"pacman", "-Ssq"}).output)) {
        known.insert(std::move(name));
    }
    std::vector<std::vector<std::string>> choices{{"intel-ucode"}, {"amd-ucode"}};
    std::error_code failed{};
    for (const auto& entry : fs::recursive_directory_iterator{"/var/lib/chwd/db", failed}) {
        if (settings.install_drivers && entry.path().filename() == "profiles.toml"sv) {
            for (auto& packages : driver_packages(read_file(entry.path().string()), settings.kernels, [&](const std::string& name) { return known.contains(name); })) {
                choices.push_back(std::move(packages));
            }
        }
    }
    msg2(fmt::format("working out the packages for {} kinds of devices", choices.size()));
    std::vector<Download> downloads{};
    std::set<std::string> taken{};
    for (const auto& packages : choices) {
        // what is installed after a driver depends on what the driver brings
        for (const bool with_later : {false, true}) {
            std::vector<std::string> asked{"--root", root, "--config", configuration, "-Sp", "--needed"};
            asked.insert(asked.end(), packages.begin(), packages.end());
            for (const auto* more : later) {
                if (with_later) {
                    asked.insert(asked.end(), more->begin(), more->end());
                }
            }
            auto of_these = needed(asked, false);
            if (!of_these) {
                return std::unexpected(of_these.error());
            }
            for (auto& download : *of_these) {
                if (taken.insert(download.name).second) {
                    downloads.push_back(std::move(download));
                }
            }
        }
    }
    return bring(downloads);
}

auto Stock::finish() noexcept -> std::expected<void, std::string> {
    if (!m_online) {
        // the directory stays as it was brought here
        return {};
    }
    std::error_code failed{};
    const auto current = m_directory + "/index";
    if (m_index != current) {
        const auto old = m_directory + "/index.old";
        fs::remove_all(old, failed);
        fs::rename(current, old, failed);
        fs::rename(m_index, current, failed);
        if (failed) {
            return std::unexpected(fmt::format("could not rename \"{}\": {}", m_index, failed.message()));
        }
        m_index = current;
        fs::remove_all(old, failed);
    }
    std::set<std::string> named{};
    for (const auto& [repository, servers] : m_servers) {
        const auto described = run({"bsdtar", "-xOf", fmt::format("{}/{}.db", m_index, repository), "*/desc"});
        if (!described.ok()) {
            // nothing is removed on a guess
            return {};
        }
        for (auto& file : files_in_database(described.output)) {
            named.insert(kept_name(file));
        }
    }
    std::vector<fs::path> outdated{};
    for (const auto& entry : fs::directory_iterator{m_directory + "/packages", failed}) {
        auto name = entry.path().filename().string();
        if (!name.contains(".pkg.tar."sv)) {
            continue;
        }
        for (const auto ending : {".part"sv, ".sig"sv}) {
            if (name.ends_with(ending)) {
                name.resize(name.size() - ending.size());
            }
        }
        if (!named.contains(name)) {
            outdated.push_back(entry.path());
        }
    }
    for (const auto& file : outdated) {
        fs::remove(file, failed);
    }
    fs::remove_all(m_directory + "/state", failed);
    return {};
}

}  // namespace headless
