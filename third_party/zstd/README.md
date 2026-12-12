# Zstandard 1.5.7

Source [facebook/zstd v1.5.7](https://github.com/facebook/zstd/tree/v1.5.7), BSD license in LICENSE.

SHA-256 of the codeload tag archive is 37D7284556B20954E56E1CA85B80226768902E2EDABD3B649E9E72C0C9012EE3.

The headers come from lib/. To regenerate the decoder from build/single_file_libs/ of the upstream source tree, run

~~~sh
python combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstddeclib.c zstddeclib-in.c
~~~

The normal project build uses the included C file directly and does not require Python.
