# Building

Everything compiles in a container; the host needs Docker and `make`.

    make            # build, verify, audit and unit-test -- the usual case
    make release    # build, verify, audit and SHA256SUMS (CI also runs make test and make rules)

## The toolchain image

The container is the **freestanding toolchain image** from the
odi-toolchain repository (<https://github.com/AndreZiviani/odi-toolchain>),
shared with the other projects for this stick: Debian `gcc-mips-linux-gnu`,
`qemu-mips-static`, and the shared ISA audit (`isa-audit`,
`isa-allowlist`). `toolchain.env` pins it **by digest** -- the one place that
names it -- and `make image` (a dependency of every target that needs it)
pulls it on first use through `scripts/toolchain-image.sh`. It is published
for `linux/amd64` and `linux/arm64`.

The package is public, so no login or token is needed: `make image` pulls it
anonymously. A GitHub token is only useful as an optional way to raise
anonymous-pull rate limits; it is never required.

A failed pull prints the fallback below.

## Building the image locally instead

    git clone https://github.com/AndreZiviani/odi-toolchain
    make -C odi-toolchain freestanding          # tags odi-toolchain-freestanding:local
    TOOLCHAIN_IMAGE=odi-toolchain-freestanding:local make

A local tag is used as is and never pulled. The binary it builds is the same
as with the pinned image: v1.0.3 rebuilt with it is byte-for-byte the
released `metricsd`.

## Moving the pin

Tag a new image version in odi-toolchain, take the digest from the summary
of its publish run, change `toolchain.env`, and rebuild. The binary should
come out identical to the one the old pin produced; if it does not, every
difference needs a reason before the change merges.

## CI

`.github/workflows/release.yml` pulls the pinned image anonymously — no
login step. Every push and PR builds and gates the binary (`make httpd`,
`make test`, `make rules`, `make verify`, `make isa`, `make sums`), so a tag
can never fail on something an ordinary commit would have caught. A pull
request that changes more than the docs and CI must also update `CHANGELOG.md`
(a separate job; the label `no-changelog` exempts it). `make silent-client-test`,
`make omcicli-test` and `make reap-test` are not part of it: they are run by hand.

## Targets

    make            # httpd, verify, isa and test -- the usual case
    make image      # pull the pinned toolchain image
    make httpd      # the exporter -> build/metricsd
    make verify     # assert the ELF shape the stick can actually load
    make isa        # the ISA gate: isa-audit and isa-allowlist, from the toolchain image
    make test       # host-native unit tests (plain cc, no Docker) and the mib_* table check
    make rules      # promtool check and unit tests of prometheus/alerts.yml (Docker)
    make run        # execute locally under qemu-user
    make silent-client-test   # the accept loop under qemu-user: silent client, long requests
    make omcicli-test         # a scrape against stand-ins for /bin/omcicli, under qemu-user
    make reap-test            # the sweep of children metricsd gave up on, under qemu-user
    make deploy BIN=... IP=... # push a file to the stick over netcat
    make release    # httpd, verify, isa and sums: the build and gates CI runs on a tag
    make sums       # SHA256SUMS over build/metricsd
    make shell      # a shell in the toolchain container
    make clean

`make run` uses qemu-user. It proves logic and syscalls but **not instruction
legality** — qemu emulates a full MIPS32 CPU and will happily execute the `mul`
and `clz` that trap on real hardware. `make isa` is the gate for that.

`make isa` fails when the binary contains an instruction known to trap, or any
floating point. A mnemonic that has never been executed on a real device is
printed as UNVERIFIED without failing the target; CI turns that into a warning.

## Releases

A release is cut only when the maintainer asks for one, after the checklist
in AGENTS.md ("Release checklist": the changelog complete, `## Unreleased`
moved into the section named after the tag). Then:

    git tag -s v1.0.0 -m "v1.0.0"
    git push origin v1.0.0

`.github/workflows/release.yml` builds in the same container this repo uses
locally, runs the tests, `verify` and the ISA audit, and publishes `metricsd`,
`SHA256SUMS` and `exporter-up.sh`, with the `## v1.0.0` section of
`CHANGELOG.md` as the release notes (generated notes, when the tag has no such
section). Every push and pull request runs the identical build and gates, so a
tag cannot fail on something an ordinary commit would have caught. Run
`make release` first if you want the build and gates without pushing.
