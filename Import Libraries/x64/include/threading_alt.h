/*
 * The platform types of the Mbed TLS threading layer: the same size and contents
 * as SRWLOCK and CONDITION_VARIABLE, without pulling windows.h into the library.
 */
#ifndef KEX_THREADING_ALT_H
#define KEX_THREADING_ALT_H

typedef struct mbedtls_platform_mutex_t {
    void *lock;
} mbedtls_platform_mutex_t;

typedef struct mbedtls_platform_condition_variable_t {
    void *condition;
} mbedtls_platform_condition_variable_t;

#endif
