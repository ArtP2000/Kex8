/*
 * Kex8 additions to the default configuration of TF-PSA-Crypto.
 *
 * TLS connections can be made from several threads at once, and the state of
 * PSA Crypto is shared by all of them. The threading primitives are provided by
 * schannex.dll (mbedtls_threading_set_alt), on top of SRW locks.
 */
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT
