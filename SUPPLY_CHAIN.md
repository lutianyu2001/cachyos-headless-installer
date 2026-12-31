# Supply Chain

What `cachyos-headless-installer` is built from, and what a published copy of it has to come with. The program is
one static file, built by [`Containerfile`](Containerfile), so everything below is inside it.

| Built in | Version | From |
|-|-|-|
| The code of this repository | the commit it is built from | here: the code of New-Cli-Installer (GPL-3.0-only) and this repository's own (GPL-3.0-or-later) |
| fmt, toml++, spdlog, RapidJSON, cpr, CTRE, yaml-cpp | the tags and commits [`CMakeLists.txt`](CMakeLists.txt) names | fetched from their repositories as the build starts |
| aria2l | the commit `CMakeLists.txt` names | fetched from its repository as the build starts, built by cargo |
| The crates aria2l uses | those its `Cargo.lock` names | crates.io, checked against that file by cargo |
| curl | the one cpr fetches | built along, with HTTP and HTTPS alone |
| OpenSSL, musl, libstdc++, Rust's standard library | those of the build image, `docker.io/library/alpine:edge` | Alpine's packages |

`cachyos-headless-installer --licenses` prints the licence text and the copyright notices of every row above, with
the exact version and the address of its source. [`cmake/Licenses.cmake`](cmake/Licenses.cmake) puts that list
together at each build: a library added to the build is added there too. The texts that Alpine's packages leave out
are in [`cmake/license-texts/`](cmake/license-texts).

[`release.yml`](.github/workflows/release.yml) builds and publishes a release from its tag, with the same list as a
file beside the program.

To build it with a changed library, change that library's version in `CMakeLists.txt`, or the image in
`Containerfile`, and build again.
