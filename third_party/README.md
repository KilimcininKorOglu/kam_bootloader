# Third-party code

Libraries that unpack the compressed files of btrfs and open encrypted disks, and keyboard layouts. The files are those of the release, without a change, except for `xkeyboard-config/`. `third_party.mk` builds them without a C library, `shim/` holds the few declarations that they ask for.

| Library          | Version | Licence                              | Release archive                | SHA-256                                                            |
|------------------|---------|--------------------------------------|--------------------------------|--------------------------------------------------------------------|
| zstd             | 1.6.0   | BSD-3-Clause (chosen, see `zstd.h`)  | `zstd-1.6.0.tar.gz`            | `2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8` |
| zlib             | 1.4     | zlib                                 | `zlib-1.4.tar.gz`              | `02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584` |
| BearSSL          | 0.6     | MIT                                  | `bearssl-0.6.tar.gz`           | `6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14` |
| Monocypher       | 4.0.2   | BSD-2-Clause (chosen, see `LICENSE`) | `monocypher-4.0.2.tar.gz`      | `38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c` |
| xkeyboard-config | 2.42    | MIT and similar                      | `xkeyboard-config-2.42.tar.xz` | `a6b06ebfc1f01fc505f2f05f265f95f67cc8873a54dd247e3c2d754b8f7e0807` |

`zstd/zstddeclib.c` is the decoder in one file. The script of the release makes it from the files in `lib`:

```sh
cd zstd-1.6.0/build/single_file_libs
python3 combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstddeclib.c zstddeclib-in.c
```

`zlib/` holds the part of the release that unpacks.

`bearssl/` holds AES, the hash functions and HMAC in their portable versions, whose run time does not depend on the key. `monocypher/` is there for Argon2.

`xkeyboard-config/layouts.c` holds the characters of ten keyboard layouts. `tools/mklayouts.py` reads them from the package `xkb-data` of Debian 13, which is this release:

```sh
docker run --rm -v "$PWD/tools:/t:ro" debian:13 sh -c 'apt-get update -qq && apt-get install -y -qq python3 libxkbcommon0 xkb-data >&2 && python3 /t/mklayouts.py 2.42' > third_party/xkeyboard-config/layouts.c
```