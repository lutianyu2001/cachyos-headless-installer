# Supply Chain

What `cachyos-headless-installer` is built from, and what a published copy of it has to come with. The program is
one static file, built by [`Containerfile`](Containerfile), so everything below is inside it.

| Built in | Version | From |
|-|-|-|
| The code of this repository | the commit it is built from | here: the code of New-Cli-Installer (GPL-3.0-only) and this repository's own (GPL-3.0-or-later) |
| fmt, toml++, spdlog, RapidJSON, cpr, CTRE, yaml-cpp | the tags and commits [`CMakeLists.txt`](CMakeLists.txt) names | fetched from their repositories as the build starts |
| curl | the one cpr fetches | built along, with HTTP and HTTPS alone |
| OpenSSL, musl, libstdc++ | those of the build image, `docker.io/library/alpine:edge` | Alpine's packages |

A published copy of the program comes with:

- the commit it was built from, so that its source can be fetched;
- the licence text of every row above, and their copyright notices.

To build it with a changed library, change that library's version in `CMakeLists.txt`, or the image in
`Containerfile`, and build again.
