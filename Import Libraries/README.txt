Mbed TLS 4.2.0, built as static libraries for x64 and x86 with Visual Studio 2019
(v142, /MT, Release), from the official release in Reference\mbedtls-4.2.0. Used by
Extended DLLs\Schannex. The license is in LICENSE.

CMake options:
  -G "Visual Studio 16 2019" -A x64|Win32 -T v142
  -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF
  -DUSE_STATIC_MBEDTLS_LIBRARY=ON -DUSE_SHARED_MBEDTLS_LIBRARY=OFF
  -DMBEDTLS_FATAL_WARNINGS=OFF -DTF_PSA_CRYPTO_FATAL_WARNINGS=OFF
  -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
  -DCMAKE_C_FLAGS="/I<directory of threading_alt.h>"
  -DTF_PSA_CRYPTO_USER_CONFIG_FILE="<path of kex_tfpsa_user.h>"

The only change to the default configuration is in kex_tfpsa_user.h, which turns on
thread safety. Code which includes these headers has to define
TF_PSA_CRYPTO_USER_CONFIG_FILE="kex_tfpsa_user.h" as well.
