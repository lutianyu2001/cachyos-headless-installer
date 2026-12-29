// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/environment.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"
#include "headless/signals.hpp"

#include <sys/mount.h>    // for mount, umount2, MS_*
#include <sys/prctl.h>    // for prctl, PR_SET_PDEATHSIG
#include <sys/syscall.h>  // for SYS_pivot_root
#include <sys/wait.h>     // for waitpid
#include <fcntl.h>        // for open, O_RDONLY
#include <sched.h>        // for unshare, CLONE_NEWNS, CLONE_NEWPID
#include <unistd.h>       // for fork, pipe2, read, write, dup2, chdir, chroot, syscall

#include <array>       // for array
#include <cerrno>      // for errno, EINTR
#include <csignal>     // for SIGKILL
#include <cstdio>      // for fflush
#include <cstdlib>     // for setenv
#include <cstring>     // for strerror
#include <filesystem>  // for create_directories, exists, is_directory

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <rapidjson/document.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

constexpr auto kRegistry   = "https://registry-1.docker.io/v2/cachyos/cachyos-v3"sv;
constexpr auto kTokenUrl   = "https://auth.docker.io/token?service=registry.docker.io&scope=repository:cachyos/cachyos-v3:pull"sv;
constexpr auto kImageKinds = "application/vnd.oci.image.index.v1+json, application/vnd.docker.distribution.manifest.list.v2+json, "
                             "application/vnd.oci.image.manifest.v1+json, application/vnd.docker.distribution.manifest.v2+json"sv;

// The certificates of the authorities, where this system keeps them: the program is built on one system and runs
// on others.
auto certificates() noexcept -> cpr::SslOptions {
    std::error_code failed{};
    for (const auto* bundle : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
             "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"}) {
        if (fs::is_regular_file(bundle, failed)) {
            return cpr::Ssl(cpr::ssl::CaInfo{bundle});
        }
    }
    return {};
}

struct Layer {
    std::string digest{};
    std::string kind{};
    std::uint64_t size{};
};

// one request of the registry, its answer as text
auto asked(const std::string& url, const std::string& token, std::string_view accept) noexcept -> std::expected<std::string, std::string> {
    cpr::Session session{};
    session.SetUrl(cpr::Url{url});
    session.SetSslOptions(certificates());
    session.SetConnectTimeout(cpr::ConnectTimeout{std::chrono::seconds{30}});
    session.SetTimeout(cpr::Timeout{std::chrono::seconds{120}});
    if (!accept.empty()) {
        session.SetHeader(cpr::Header{{"Accept", std::string{accept}}});
    }
    if (!token.empty()) {
        session.SetBearer(cpr::Bearer{token});
    }
    const auto answer = session.Get();
    if (answer.status_code != 200) {
        return std::unexpected(fmt::format("`{}`: {}", url,
            answer.status_code == 0 ? answer.error.message : fmt::format("HTTP status {}", answer.status_code)));
    }
    return answer.text;
}

// the layers of the image for this kind of computer, the lowest first
auto layers_of_image(const std::string& token) noexcept -> std::expected<std::vector<Layer>, std::string> {
    auto text = asked(fmt::format("{}/manifests/latest", kRegistry), token, kImageKinds);
    if (!text) {
        return std::unexpected(std::move(text.error()));
    }
    rapidjson::Document manifest{};
    manifest.Parse(text->c_str());
    // an index names an image for each kind of computer
    if (!manifest.HasParseError() && manifest.IsObject() && manifest.HasMember("manifests") && manifest["manifests"].IsArray()) {
        std::string digest{};
        for (const auto& entry : manifest["manifests"].GetArray()) {
            if (!entry.IsObject() || !entry.HasMember("platform") || !entry.HasMember("digest") || !entry["digest"].IsString()) {
                continue;
            }
            const auto& platform = entry["platform"];
            const auto is        = [&](const char* key, std::string_view value) {
                return platform.IsObject() && platform.HasMember(key) && platform[key].IsString() && platform[key].GetString() == value;
            };
            if (is("architecture", "amd64"sv) && is("os", "linux"sv)) {
                digest = entry["digest"].GetString();
                break;
            }
        }
        if (digest.empty()) {
            return std::unexpected("the image of CachyOS has no version for `x86_64`"s);
        }
        text = asked(fmt::format("{}/manifests/{}", kRegistry, digest), token, kImageKinds);
        if (!text) {
            return std::unexpected(std::move(text.error()));
        }
        manifest.Parse(text->c_str());
    }
    if (manifest.HasParseError() || !manifest.IsObject() || !manifest.HasMember("layers") || !manifest["layers"].IsArray()) {
        return std::unexpected("the registry's description of CachyOS's image is not as expected"s);
    }
    std::vector<Layer> layers{};
    for (const auto& entry : manifest["layers"].GetArray()) {
        if (!entry.IsObject() || !entry.HasMember("digest") || !entry["digest"].IsString()) {
            return std::unexpected("the registry's description of CachyOS's image is not as expected"s);
        }
        Layer layer{.digest = entry["digest"].GetString()};
        if (entry.HasMember("mediaType") && entry["mediaType"].IsString()) {
            layer.kind = entry["mediaType"].GetString();
        }
        if (entry.HasMember("size") && entry["size"].IsUint64()) {
            layer.size = entry["size"].GetUint64();
        }
        if (!layer.digest.starts_with("sha256:"sv)) {
            return std::unexpected(fmt::format("a checksum of a kind this program does not know: `{}`", layer.digest));
        }
        layers.push_back(std::move(layer));
    }
    if (layers.empty()) {
        return std::unexpected("CachyOS's image is empty"s);
    }
    return layers;
}

// how `tar` unpacks a layer of that kind from its input
auto unpacking(const Layer& layer, const std::string& root, const std::string& from) noexcept -> std::vector<std::string> {
    std::vector<std::string> tar{"tar", "-x", "-p", "--numeric-owner", "-C", root, "-f", from};
    if (layer.kind.ends_with("+zstd"sv)) {
        tar.emplace_back("--zstd");
    } else if (!layer.kind.ends_with(".tar"sv)) {
        tar.emplace_back("-z");
    }
    return tar;
}

// A layer says with a file named `.wh.<NAME>` that `<NAME>` of the layers below it is gone.
void apply_removals(const std::string& root) noexcept {
    std::error_code failed{};
    std::vector<fs::path> marks{};
    for (auto entry = fs::recursive_directory_iterator{root, fs::directory_options::skip_permission_denied, failed};
         !failed && entry != fs::recursive_directory_iterator{}; entry.increment(failed)) {
        if (entry->path().filename().string().starts_with(".wh."sv)) {
            marks.push_back(entry->path());
        }
    }
    for (const auto& mark : marks) {
        const auto name = mark.filename().string().substr(4);
        if (!name.starts_with(".wh."sv)) {
            fs::remove_all(mark.parent_path() / name, failed);
        }
        fs::remove(mark, failed);
    }
}

// downloads a layer and unpacks it while it comes, or keeps it in `cache` first
auto fetch_layer(const Layer& layer, const std::string& token, const std::string& root, const std::string& cache) noexcept
    -> std::expected<void, std::string> {
    const auto checksum = layer.digest.substr("sha256:"sv.size());
    const auto kept     = cache.empty() ? std::string{} : fmt::format("{}/{}.layer", cache, checksum);
    std::error_code failed{};
    if (!kept.empty() && fs::is_regular_file(kept, failed)) {
        if (run({"sha256sum", kept}).output.starts_with(checksum)) {
            msg2(fmt::format("from `{}`", kept));
            if (!run(unpacking(layer, root, kept)).ok()) {
                return std::unexpected("could not unpack CachyOS's root file system"s);
            }
            return {};
        }
        fs::remove(kept, failed);
    }

    const auto part = kept + ".part";
    Feed sum{{"sha256sum"}, true};
    // to a file where it is kept, else straight into `tar`
    Feed sink{kept.empty() ? unpacking(layer, root, "-") : std::vector<std::string>{"dd", "of=" + part, "bs=1M", "status=none"}};
    bool taken{true};
    int tenth{0};

    cpr::Session session{};
    session.SetUrl(cpr::Url{fmt::format("{}/blobs/{}", kRegistry, layer.digest)});
    session.SetSslOptions(certificates());
    session.SetBearer(cpr::Bearer{token});
    session.SetConnectTimeout(cpr::ConnectTimeout{std::chrono::seconds{30}});
    // a download that stands still for a minute has failed
    session.SetLowSpeed(cpr::LowSpeed{1, 60});
    session.SetWriteCallback(cpr::WriteCallback{[&](const std::string_view& data, intptr_t) -> bool {
        taken = sum.write(data) && sink.write(data);
        return taken && interrupted() == 0;
    }});
    session.SetProgressCallback(cpr::ProgressCallback{[&](cpr::cpr_off_t total, cpr::cpr_off_t now, cpr::cpr_off_t, cpr::cpr_off_t, intptr_t) -> bool {
        if (total > 0 && now * 10 / total > tenth) {
            tenth = static_cast<int>(now * 10 / total);
            msg2(fmt::format("{} of {} MiB", now >> 20U, total >> 20U));
        }
        return true;
    }});
    const auto answer = session.Get();
    const auto summed = sum.finish();
    const auto sunk   = sink.finish();
    if (answer.status_code != 200 || !taken) {
        fs::remove(part, failed);
        return std::unexpected(fmt::format("could not download CachyOS's root file system: {}",
            answer.status_code == 0 ? answer.error.message : fmt::format("HTTP status {}", answer.status_code)));
    }
    if (!summed.output.starts_with(checksum)) {
        fs::remove(part, failed);
        return std::unexpected("what was downloaded as CachyOS's root file system does not have the checksum the registry names"s);
    }
    if (!sunk.ok()) {
        fs::remove(part, failed);
        return std::unexpected(kept.empty() ? "could not unpack CachyOS's root file system"s : fmt::format("could not write `{}`", part));
    }
    if (!kept.empty()) {
        fs::rename(part, kept, failed);
        if (failed || !run(unpacking(layer, root, kept)).ok()) {
            return std::unexpected("could not unpack CachyOS's root file system"s);
        }
    }
    return {};
}

auto fetch_root(const std::string& root, const std::string& cache) noexcept -> std::expected<void, std::string> {
    auto token_text = asked(std::string{kTokenUrl}, {}, {});
    if (!token_text) {
        return std::unexpected(std::move(token_text.error()));
    }
    rapidjson::Document token{};
    token.Parse(token_text->c_str());
    if (token.HasParseError() || !token.IsObject() || !token.HasMember("token") || !token["token"].IsString()) {
        return std::unexpected("the registry gave no token to download with"s);
    }
    const std::string bearer{token["token"].GetString()};
    auto layers = layers_of_image(bearer);
    if (!layers) {
        return std::unexpected(std::move(layers.error()));
    }
    for (const auto& layer : *layers) {
        if (auto fetched = fetch_layer(layer, bearer, root, cache); !fetched) {
            return fetched;
        }
        apply_removals(root);
    }
    return {};
}

// what stops the environment's set-up
[[noreturn]] void give_up(std::string_view what) noexcept {
    fmt::print(stderr, "==> ERROR: {}: {}\n", what, std::strerror(errno));
    std::fflush(nullptr);
    ::_exit(1);
}

// (not named `bind`: called with a `std::string`, that name finds `std::bind`, which does nothing here)
void attach(const std::string& from, const std::string& to, unsigned long flags = 0) noexcept {
    std::error_code failed{};
    fs::create_directories(to, failed);
    if (::mount(from.c_str(), to.c_str(), nullptr, MS_BIND | flags, nullptr) != 0) {
        give_up(fmt::format("could not make `{}` appear at `{}`", from, to));
    }
}

// The mounts of the environment, made by its first process, where no other process of the computer sees them.
void enter(const std::string& root, const std::string& shared, const std::string& cache) noexcept {
    // nothing mounted or unmounted from here on reaches the system this was started on
    if (::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
        give_up("could not separate the environment's mounts from the system's");
    }
    const auto packages = fmt::format("{}/packages", cache);
    if (root.empty()) {
        // the processes of this environment alone
        if (::mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) != 0) {
            give_up("could not mount `/proc`");
        }
        if (!cache.empty()) {
            attach(packages, "/var/cache/pacman/pkg");
        }
    } else {
        attach(root, root, MS_REC);
        std::error_code failed{};
        fs::create_directories(root + "/proc", failed);
        if (::mount("proc", (root + "/proc").c_str(), "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) != 0) {
            give_up("could not mount `/proc`");
        }
        // this computer's devices, and what `udev` knows of them
        attach("/sys", root + "/sys", MS_REC);
        attach("/dev", root + "/dev", MS_REC);
        if (fs::is_directory("/run/udev", failed)) {
            attach("/run/udev", root + "/run/udev");
            if (::mount(nullptr, (root + "/run/udev").c_str(), nullptr, MS_BIND | MS_REMOUNT | MS_RDONLY, nullptr) != 0) {
                give_up("could not keep the install from what `udev` knows of the devices");
            }
        }
        attach(shared, root + shared);
        if (!cache.empty()) {
            attach(packages, root + "/var/cache/pacman/pkg");
        }
        if (::chdir(root.c_str()) != 0) {
            give_up("could not enter CachyOS's root file system");
        }
        // the root file system becomes `/`, and the old one goes out of sight
        if (::syscall(SYS_pivot_root, ".", ".") == 0) {
            if (::umount2(".", MNT_DETACH) != 0) {
                give_up("could not leave the system's own file systems");
            }
        } else if (::chroot(".") != 0) {
            give_up("could not enter CachyOS's root file system");
        }
        if (::chdir("/") != 0) {
            give_up("could not enter CachyOS's root file system");
        }
        ::setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/bin", 1);
        ::setenv("HOME", "/root", 1);
        // no systemd runs here that the packages' install scripts could talk to
        ::setenv("SYSTEMD_OFFLINE", "1", 1);
    }
    // The firmware's boot entries are the business of this program alone, outside the environment: whatever runs
    // in it (the boot loaders' own install commands, the hooks of packages) finds no firmware variables and can
    // write none.
    std::error_code failed{};
    if (fs::is_directory("/sys/firmware/efi/efivars", failed)
        && ::mount("tmpfs", "/sys/firmware/efi/efivars", "tmpfs", 0, "mode=755") != 0) {
        give_up("could not hide the firmware's variables from the install");
    }
    // the messages of the programs that are run are read
    ::setenv("LC_ALL", "C.UTF-8", 1);
}

auto status_of(int waited) noexcept -> int {
    return WIFEXITED(waited) ? WEXITSTATUS(waited) : 128 + WTERMSIG(waited);
}

void write_all(int fd, std::string_view data) noexcept {
    while (fd >= 0 && !data.empty()) {
        const auto written = ::write(fd, data.data(), data.size());
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        data.remove_prefix(static_cast<std::size_t>(written));
    }
}

}  // namespace

auto live_system() noexcept -> bool {
    const auto kind = run({"findmnt", "-no", "FSTYPE", "/"}, {.quiet = true}).output;
    return kind == "overlay"sv || kind == "tmpfs"sv || kind == "rootfs"sv || kind == "squashfs"sv;
}

auto Environment::make(int log, const std::string& cache) noexcept -> std::expected<std::unique_ptr<Environment>, std::string> {
    std::unique_ptr<Environment> environment{new (std::nothrow) Environment{}};
    if (!environment || !environment->m_shared.made()) {
        return std::unexpected("could not make a directory under `/run`"s);
    }
    environment->m_log = log;
    std::error_code failed{};
    if (!cache.empty()) {
        environment->m_cache = fs::absolute(cache, failed).string();
        fs::create_directories(environment->m_cache + "/packages", failed);
        if (failed) {
            return std::unexpected(fmt::format("could not make the directory `{}`", environment->m_cache));
        }
    }

    bool cachyos{false};
    for (const auto line : lines_of(read_file("/etc/os-release"))) {
        cachyos = cachyos || line == "ID=cachyos"sv || line == "ID=\"cachyos\""sv;
    }
    const bool live = live_system();
    if (live && cachyos) {
        return environment;
    }

    for (const auto command : {"tar"sv, "sha256sum"sv, "gzip"sv}) {
        if (!installed(command)) {
            return std::unexpected(fmt::format("`{}` is not installed", command));
        }
    }
    // A live system keeps its files in memory, so the root file system goes there too, in a file system of its own
    // that may take what the live system's own may not. An installed system has a disk for it.
    environment->m_root = std::make_unique<WorkDirectory>(live ? "/run"sv : "/var/tmp"sv);
    if (!environment->m_root->made()) {
        return std::unexpected("could not make a directory for CachyOS's root file system"s);
    }
    const auto& root = environment->m_root->path();
    if (live && ::mount("tmpfs", root.c_str(), "tmpfs", 0, "size=75%,mode=755") != 0) {
        return std::unexpected(fmt::format("could not mount a file system in memory at `{}`: {}", root, std::strerror(errno)));
    }
    msg2("downloading CachyOS's root file system (the image `docker.io/cachyos/cachyos-v3`)");
    if (auto fetched = fetch_root(root, environment->m_cache); !fetched) {
        return std::unexpected(std::move(fetched.error()));
    }
    // it is `/` in the environment, where programs also run as other users than root
    fs::permissions(root, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec, failed);
    // the names of other computers are looked up as this system does
    static_cast<void>(fs::remove(root + "/etc/resolv.conf", failed));
    if (!write_file(root + "/etc/resolv.conf", read_file("/etc/resolv.conf"))) {
        return std::unexpected("could not write the name servers into CachyOS's root file system"s);
    }
    return environment;
}

auto Environment::run(const std::function<int()>& work, const std::function<void(std::string_view)>& on_line) noexcept -> int {
    int output[2]{-1, -1};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
    if (::pipe2(output, O_CLOEXEC) != 0) {
        return 1;
    }
    std::fflush(nullptr);
    const auto outer = ::fork();
    if (outer < 0) {
        return 1;
    }
    if (outer == 0) {
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        ::close(output[0]);
        const int null = ::open("/dev/null", O_RDONLY);
        ::dup2(null, STDIN_FILENO);
        ::dup2(output[1], STDOUT_FILENO);
        ::dup2(output[1], STDERR_FILENO);
        // Mounts and processes of its own. The processes are those of the next process started and of what it
        // starts: when it ends, the kernel ends them all, and the mounts go with the last of them.
        if (::unshare(CLONE_NEWNS | CLONE_NEWPID) != 0) {
            give_up("could not make an environment of its own for the install (is this run as root?)");
        }
        const auto first = ::fork();
        if (first < 0) {
            give_up("could not start the environment's first process");
        }
        if (first == 0) {
            ::prctl(PR_SET_PDEATHSIG, SIGKILL);
            enter(m_root ? m_root->path() : std::string{}, m_shared.path(), m_cache);
            const int status = work();
            std::fflush(nullptr);
            ::_exit(status);
        }
        int waited = 0;
        while (::waitpid(first, &waited, 0) < 0 && errno == EINTR) { }
        ::_exit(status_of(waited));
    }
    ::close(output[1]);
    kill_on_signal(outer);

    std::string line{};
    std::array<char, 8192> buffer{};
    while (true) {
        const auto count = ::read(output[0], buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        const std::string_view data{buffer.data(), static_cast<std::size_t>(count)};
        write_all(STDOUT_FILENO, data);
        write_all(m_log, data);
        if (!on_line) {
            continue;
        }
        for (const char ch : data) {
            if (ch == '\n' || ch == '\r') {
                on_line(line);
                line.clear();
            } else {
                line += ch;
            }
        }
    }
    ::close(output[0]);
    int waited = 0;
    while (::waitpid(outer, &waited, 0) < 0 && errno == EINTR) { }
    kill_on_signal(0);
    return status_of(waited);
}

}  // namespace headless
