# Third-party code

Libraries that unpack the compressed files of btrfs. The files are those of the release, without a change. `third_party.mk` builds them without a C library, `shim/` holds the few declarations that they ask for.

| Library | Version | Licence                             | Release archive     | SHA-256                                                            |
|---------|---------|-------------------------------------|---------------------|--------------------------------------------------------------------|
| zstd    | 1.6.0   | BSD-3-Clause (chosen, see `zstd.h`) | `zstd-1.6.0.tar.gz` | `2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8` |
| zlib    | 1.4     | zlib                                | `zlib-1.4.tar.gz`   | `02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584` |

`zstd/zstddeclib.c` is the decoder in one file. The script of the release makes it from the files in `lib`:

```sh
cd zstd-1.6.0/build/single_file_libs
python3 combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstddeclib.c zstddeclib-in.c
```

`zlib/` holds the part of the release that unpacks.
